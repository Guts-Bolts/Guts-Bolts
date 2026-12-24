// Ball Bearing Bash uses the Follow camera (it swings behind your marble by itself), and its
// file knows its id on the server, so the Guts account can open it in Studio and Save / Publish
// update the live game (src/online/BuiltinGames.h; the server keeps those changes, see
// builtin-game-edits.test.mjs).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const doc = JSON.parse(readFileSync(new URL('../../games/Ball Bearing Bash.gbscene', import.meta.url), 'utf8'));

test('Ball Bearing Bash starts with the Follow camera', () => {
  assert.equal(doc.world.cameraType, 'Follow');
});

test('its file knows its id on the server (the built-in game the Guts account owns)', () => {
  assert.equal(doc.info.published, 'game-ball-bearing-bash');
});
