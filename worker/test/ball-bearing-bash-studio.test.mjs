// Ball Bearing Bash in Studio: it uses the Follow camera (it swings behind your marble by itself), and its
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

// Map folders: each round plays on a map from Workspace > Maps (Sky Arena to start with), and
// Workspace > Hidden Maps keeps maps that aren't played, so new ones can be built in Studio.
const top = (name) => doc.workspace.children.find((c) => c.name === name);
const child = (node, name) => (node.children || []).find((c) => c.name === name);
const find = (node, name) => node.name === name ? node : (node.children || []).map((c) => find(c, name)).find(Boolean);
const server = find(doc.workspace, 'BearingBash').source;

test('the arena is a map in the Maps folder, with a Hidden Maps folder next to it', () => {
  const maps = top('Maps'), sky = maps && child(maps, 'Sky Arena');
  assert.ok(sky, 'Maps > Sky Arena');
  for (const part of ['Floor', 'Hill', 'HillZone', 'Ramps', 'Bumpers', 'JumpPads']) assert.ok(child(sky, part), part);
  assert.ok(top('Hidden Maps'), 'Hidden Maps');
  assert.equal(top('Arena'), undefined, 'no loose arena left in the Workspace');
});

test('the game plays whichever maps are in Maps, and never the hidden ones', () => {
  assert.match(server, /workspace:WaitForChild\("Maps"\)/);
  assert.match(server, /useMap\(pickMap\(\)\)/, 'each round picks a map');
  assert.match(server, /hiddenMaps\.Parent = Storage/, 'Hidden Maps is put away while playing');
  assert.doesNotMatch(server, /workspace\.Arena\b/, 'nothing still looks for the old Arena');
  for (const name of ['Ramps', 'Bumpers', 'JumpPads']) assert.match(server, new RegExp(`mapParts\\("${name}"\\)`), name + ' can be left out of a map');
});
