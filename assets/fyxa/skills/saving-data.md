# Saving player data between visits

Use this when progress, coins, items or settings should still be there next time someone plays.

Easiest: add_game_system leaderboard {save: true} (and checkpoints {save: true}) already save their numbers.

Your own saving (a Script in ServerScriptService):
  local Players = game:GetService("Players")
  local store = game:GetService("DataStoreService"):GetDataStore("PlayerData")
  Players.PlayerAdded:Connect(function(player)
      local ok, data = pcall(function() return store:GetAsync("player_" .. player.UserId) end)
      if ok and type(data) == "table" then
          -- put the saved values back
      end
  end)
  local function save(player)
      pcall(function() store:SetAsync("player_" .. player.UserId, { coins = 0 --[[ your values ]] }) end)
  end
  Players.PlayerRemoving:Connect(save)
  game:BindToClose(function()
      for _, p in ipairs(Players:GetPlayers()) do save(p) end
  end)

Rules that keep data safe:
- Always wrap GetAsync / SetAsync / UpdateAsync in pcall: they can fail.
- Use UpdateAsync(key, function(old) return new end) when two servers might change the same key.
- Save on PlayerRemoving, in game:BindToClose, and every minute or so (task.wait(60) loop) in case a server stops suddenly.
- Use a key with the player's UserId, not their name (names can change).
- Leaderboards of the best players: DataStoreService:GetOrderedDataStore(name) with SetAsync and GetSortedAsync.
- Only Scripts on the server can save. LocalScripts can't.
