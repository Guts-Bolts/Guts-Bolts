# Coins, points and the leaderboard

Use this for coins to collect, points, scores, kills, wins or anything shown on the player list.

- Numbers on the player list: add_game_system {system: "leaderboard", stats: ["Coins", "Wins"], save: true}. Every player gets a Folder named leaderstats with an IntValue per stat (up to 4 show on the list). save: true keeps them between visits.
- Coins to pick up: add_game_system {system: "collectibles", name: "Coin", stat: "Coins", amount: 1, respawn: 10}. Any part called Coin (or tagged Coin) gives points when touched, then comes back after `respawn` seconds. insert_object "Coin" makes a spinning coin; copy it around with build or run_lua.
- Changing a number from your own Script (server only):
  local stats = player:FindFirstChild("leaderstats")
  if stats then stats.Coins.Value = stats.Coins.Value + 1 end
- Find the player from a touch: local player = game.Players:GetPlayerFromCharacter(hit.Parent).
- Show it on screen too: a ScreenGui with a TextLabel and a LocalScript that sets label.Text = "Coins: " .. stats.Coins.Value on stats.Coins.Changed.

Never change these numbers from a LocalScript: other players and the server won't see it, and cheaters could.
Test with playtest start, then get_object on the player's leaderstats, and get_errors {run: "latest"}.
