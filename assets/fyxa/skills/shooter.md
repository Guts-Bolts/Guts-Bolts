# Shooter: guns, damage and hits

Use this for guns, shooters, laser tag and anything that fires.

Quick: insert_object "Blaster" {parent: "StarterPack"}. It is a working gun (hold to fire, R to reload, 20 damage).

Your own gun (a Tool in StarterPack):
- Handle part (the grip; the barrel points along the Handle's -Z), a small see-through part "Muzzle" at the tip, a RemoteEvent "Fire", a LocalScript and a Script.
- LocalScript: on tool.Activated, send fire:FireServer("shoot", player:GetMouse().Hit.Position). R (UserInputService.InputBegan) sends "reload".
- Script: fire.OnServerEvent:Connect(function(player, action, target) ... end). Never trust the client: check the tool is held by that player (Players:GetPlayerFromCharacter(tool.Parent) == player), the fire delay with time(), ammo, and typeof(target) == "Vector3". Then workspace:Raycast(muzzle.Position, (target - muzzle.Position).Unit * range, params) and humanoid:TakeDamage(damage) on a hit.
- Bullets that fly and drop: FireBullet(origin, velocity, {Damage, Range, Ignore, Pierce, Ricochet}) does the travel and the hit for you.

Score kills with add_game_system leaderboard {stats: ["Kills"]} and add 1 in the server Script when a hit takes a humanoid's Health to 0.
Test with playtest start and get_errors {run: "latest"}.
