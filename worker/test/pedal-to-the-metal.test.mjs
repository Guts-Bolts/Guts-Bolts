// Pressing Play staying smooth in big games (Pedal to the Metal) is on the Updates page and the roadmap.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { BUILT_IN_UPDATES } from '../updates.js';
import update from '../updates/pedal-to-the-metal.js';
import item from '../roadmap/play-big-game-speed.js';

test('the update is on the Updates page', () => {
  assert.ok(BUILT_IN_UPDATES.includes(update));
  const text = [update.name, update.summary, ...update.items].join(' ');
  for (const word of ['Play', 'water', 'character', 'echo'])
    assert.ok(text.includes(word), `mentions ${word}`);
  assert.ok(!/marketplace|roblox/i.test(text));
});

test('the work is on the roadmap', () => {
  assert.ok(['working', 'done'].includes(item.status));
  if (item.status === 'done') assert.ok(item.pr > 0 && item.version);
  assert.ok(item.title.length < 80 && item.text.length < 600);
  assert.ok(!/roblox/i.test(item.title + item.text));
});
