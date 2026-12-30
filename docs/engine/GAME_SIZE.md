# How many parts fit in a game

There is no part count limit in the engine. What stops a game growing is the size of the
file you publish: the server takes a game of up to 24 MB (`MAX_SIZE.game` in
`worker/server.js`, `kMaxGame` in `src/server/Protocol.h`, kept the same). A model or gear
can be up to 4 MB.

## Making the file smaller (December 29, 2026)

`Serializer::saveSceneShort` is what Publish, File > Save and the save to the cloud use:

- **Short numbers** (`shortenNumbers`). A float like 83.3 used to be written as
  83.30000305175781 (the JSON library keeps floats as doubles). Each one is now written
  with the fewest digits that read back as the very same float, so nothing moves.
- **Usual settings left out** (`trimDefaults`). A part that is anchored, can collide,
  casts a shadow, isn't see-through and is Plastic doesn't write those five settings,
  because the loader has filled in exactly those values when they're missing since the
  first version. Older versions read these files the same way.

Undo snapshots and copy/paste still use the plain `saveScene`, which is faster.

| 20,000 part test city (`BigGameSpeedTests --report`) | Before | After |
| --- | --- | --- |
| Published size | 7.6 MB | 4.2 MB |
| Parts like it that fit in 24 MB | about 63,000 | about 115,000 |

`ShortNumbersTests` checks every float reads back exactly and that a whole game saved
short loads back as exactly the same game.

## Other limits that came too early

- Fyxa (the AI builder) could add 2,000 parts in one call; now 10,000.
- Publish warned about lag from 700 parts / 1,000 objects; now from 30,000 / 40,000,
  since Play no longer walks every part every frame (see `BIG_GAMES.md`).
- Performance Doctor flags a game from 25,000 parts / 60,000 objects.
