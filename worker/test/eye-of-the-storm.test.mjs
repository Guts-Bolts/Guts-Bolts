// Smooth pools + characters looking at each other (Eye of the Storm) are on the Updates page and the roadmap.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { BUILT_IN_UPDATES } from '../updates.js';
import update from '../updates/eye-of-the-storm.js';
import roadmap from '../roadmap/eye-of-the-storm.js';

test('Eye of the Storm is on the Updates page', () => {
  assert.ok(BUILT_IN_UPDATES.includes(update));
  assert.equal(update.id, 'eye-of-the-storm');
  const text = [update.name, update.summary, ...update.items].join(' ');
  for (const word of ['foam', 'look at each other']) assert.ok(text.includes(word), `mentions ${word}`);
  assert.ok(!/marketplace|roblox/i.test(text));
});

test('Eye of the Storm is on the roadmap', () => {
  assert.equal(roadmap.id, 'eye-of-the-storm');
  assert.ok(['working', 'done'].includes(roadmap.status));
  assert.ok(roadmap.title.length < 80 && roadmap.text.length < 600);
});
