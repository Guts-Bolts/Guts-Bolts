# Tycoon: earn money, buy upgrades

Use this for tycoons, droppers, factories or "click to earn" games.

1. Money: add_game_system {system: "leaderboard", stats: ["Cash"], save: true}. Scripts change it with player.leaderstats.Cash.Value = player.leaderstats.Cash.Value + amount (on the server only).
2. A dropper: a Script that every few seconds makes a small part (Instance.new("Part")), places it above a conveyor and sets part.Parent = workspace. A collector part at the end uses part.Touched to destroy the drop and add Cash to the owner.
3. Buy buttons: a part with a ProximityPrompt (prompt.Triggered:Connect(function(player) ... end)) or a ClickDetector (MouseClick gives the player). On the server, check the price, take the Cash, then show the next upgrade (set its parts' Transparency to 0 and CanCollide to true, or move a Model in from ServerStorage).
4. Owner: store who owns the plot (an ObjectValue or a StringValue with the player's name) so only they earn from it.
5. Saving: leaderboard save: true keeps Cash between visits. To keep bought upgrades too, see the saving-data guide.

Keep money changes on the server (Scripts), never in LocalScripts. Test with playtest start and get_errors {run: "latest"}.
