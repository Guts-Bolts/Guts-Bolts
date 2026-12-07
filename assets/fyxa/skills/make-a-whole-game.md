# Make a whole game: the order that works

Use this when someone asks for a complete game ("make me a ... game") rather than one object.

1. Look first: get_game_tree to see what is already there (the Baseplate's top is the ground at Y = 0).
2. Pick a small plan: what the player does, how they win, what is on screen. Say it in one or two lines.
3. Build the world: build (up to 500 parts in one call, `repeat` for rows and stairs), terrain for hills and water, generate_level for a ready Obby or Dungeon, set_atmosphere for the mood.
4. Add the rules with add_game_system before writing scripts by hand. It already has tested systems: leaderboard, teams, rounds, collectibles, checkpoints, shop. They work together (rounds, collectibles, checkpoints and shop use the leaderboard's numbers).
5. Add ready-made things with insert_object by name: "Kill Brick", "Coin", "Jump Pad", "Checkpoint", "Moving Platform", "Zombie", "NPC", "Car", "Classic Sword", "Blaster" and more.
6. Only then write custom scripts with create_script (Script in ServerScriptService for rules, LocalScript for the screen and input).
7. Test: playtest start, then get_errors {run: "latest"}, screenshot, playtest stop. Fix what broke and test again.
8. Tell the user what you made and how to play it. Only claim what the tools confirmed.

Keep each step small. If a step fails, fix that step before moving on.
