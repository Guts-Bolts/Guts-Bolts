// Roblox-style ragdolls: switching Motor6Ds off makes the body floppy (Cut the Strings).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { BUILT_IN_UPDATES } from '../updates.js';
import update from '../updates/cut-the-strings.js';
import item from '../roadmap/cut-the-strings.js';

test('the update is on the Updates page', () => {
  assert.ok(BUILT_IN_UPDATES.includes(update));
  const text = [update.name, update.summary, ...update.items].join(' ');
  for (const word of ['Motor6D', 'BallSocketConstraint', 'NPCs', 'PlatformStand', 'multiplayer'])
    assert.ok(text.includes(word), `mentions ${word}`);
  assert.ok(!/marketplace/i.test(text));
});

test('the work is on the roadmap', () => {
  assert.equal(item.id, 'cut-the-strings');
  assert.ok(['working', 'done'].includes(item.status));
  assert.ok(item.title.length < 80 && item.text.length < 600);
});
