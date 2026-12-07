# Obby: a jumping course with checkpoints

Use this for obbies, parkour or "jump from platform to platform" games.

Fastest way: generate_level {style: "Obby", count: 20, tries: 20}. It makes platforms with lava below, checks a path exists from start to goal, and the same seed always makes the same level.

By hand:
- Platforms: build with `repeat`, e.g. {name: "Step", size: [4, 0.5, 4], position: [0, 2, -6], repeat: {count: 10, step: [0, 0.6, -6]}}. A character jumps about 3.6 units high and walks 6 units a second, so keep gaps under about 5 units and rises under 3.
- Hazards: insert_object "Kill Brick" (touching it knocks the player out), "Spinner", "Fading Platform", "Moving Platform", "Saw Blade", "Spike Trap". Helpers: "Jump Pad", "Speed Pad", "Trampoline".
- Checkpoints: add_game_system {system: "checkpoints", save: true}. Parts called Checkpoint save your stage (a Stage number on the player list) and you respawn there. Name each stage part Checkpoint and put them in order along the course.
- A spawn at the start: insert_object "SpawnLocation".

Test it: playtest start, then playtest_input to walk and jump, screenshot, get_errors {run: "latest"}, playtest stop.
