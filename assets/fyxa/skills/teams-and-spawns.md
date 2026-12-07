# Teams and spawn points

Use this for red vs blue, cops and robbers, or any game where players are split into sides.

- add_game_system {system: "teams", teams: [{name: "Red", color: "red"}, {name: "Blue", color: "blue"}], at: [0, 0, 0], spread: 20}. It makes 2 to 8 Teams, auto-assigns players and (spawns: true) puts a coloured SpawnLocation for each team around `at`.
- In scripts: player.Team, team:GetPlayers(), Players:GetPlayers(). A Team lives in the Teams folder with a TeamColor (BrickColor.new("Bright blue") or a Color3) and AutoAssignable.
- Move a player to a team: player.Team = game.Teams.Red, then player:LoadCharacter() to respawn them at their team's spawn.
- The player list shows each team's players under its name in its colour, with the team totals of the leaderboard's stats.
- Respawn time: Players.RespawnTime (seconds). Players.CharacterAutoLoads = false makes dead players wait until a script calls LoadCharacter (good for rounds).
- A single starting point for everyone: insert_object "SpawnLocation" (the "Spawn Location" ready-made is where the player appears when you press Play).

Combine with rounds (add_game_system rounds) for team matches, and with leaderboard stats like Kills.
