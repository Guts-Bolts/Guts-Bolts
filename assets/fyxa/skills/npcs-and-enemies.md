# NPCs and enemies

Use this for zombies, monsters, guards, shopkeepers, pets or any character that is not a player.

Ready-made:
- insert_object "Zombie": chases the nearest player and bites, and finds its way around walls.
- insert_object "NPC": a plain character with a Humanoid that does nothing until your scripts walk or animate it.
- insert_object "Rig": a character model for animations.

Make it walk (a Script, usually inside the NPC):
- humanoid:MoveTo(position) walks in a straight line.
- humanoid:PathfindTo(target) walks there by itself, going around walls and jumping; it waits until it arrives (true) or gives up (false). target can be a Vector3, a part or a character.
- Step by step: local path = PathfindingService:CreatePath({AgentRadius = 0.6, AgentCanJump = true}), path:ComputeAsync(npc.HumanoidRootPart.Position, target), then walk each of path:GetWaypoints().

An enemy that chases: loop with task.wait(0.5), find the nearest player's character (Players:GetPlayers()), PathfindTo it, and when close call humanoid:TakeDamage(10) on the player's Humanoid with a cooldown.

Animations: make_animation {rig, prompt: "wave twice, then bow"} makes one from plain words; a Script plays it with humanoid:LoadAnimation(anim):Play().

Check paths before playtesting: bake_navmesh, then find_path {from, to}. During a playtest walk_character_to moves a character for a quick test.
Remember health: humanoid.Health, humanoid.MaxHealth and humanoid.Died:Connect(function() ... end).
