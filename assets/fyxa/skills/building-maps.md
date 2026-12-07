# Building maps and structures with parts

Use this for houses, cities, arenas, bridges, stairs, walls and any map made of parts.

Know the space:
- +Y is up. The Baseplate's top is the ground at Y = 0. Position is a part's CENTRE, so a part of height h rests on the ground at Y = h / 2.
- A character is about 2.6 units tall, so doors need about 4 high and 2.5 wide; walls about 6 to 8 high.
- Orientation is [x, y, z] in degrees; turning left/right is Y.

Make it with build (up to 500 parts per call, all checked before anything is made):
- build {model: "House", parts: [{name: "Floor", size: [20, 1, 20], position: [0, 0.5, 0], material: "Wood"}, ...]}
- Rows and stairs with repeat: {name: "Step", position: [0, 0.25, 0], size: [4, 0.5, 1.5], repeat: {count: 10, step: [0, 0.5, -1.5]}}
- Materials: Plastic, Wood, Brick, Concrete, Metal, Neon, Glass, Grass, Sand, Slate, Marble. Colours: [r, g, b], "#rrggbb" or names like "dark green".
- Add more to the same Model later with build {into: "House"}; move a whole build with `at`.
- build warns about parts sunk into each other, below the world, or floating with nothing under them: read the warnings and fix them.

Big builds (a city): plan a grid, build one block at a time (roads, then buildings, then details), screenshot after each batch, and fix gaps before moving on. Ready-made props ("Lamp Post", "Car") make it feel alive.
Maps that rounds copy in go in ServerStorage (parent: "ServerStorage").
