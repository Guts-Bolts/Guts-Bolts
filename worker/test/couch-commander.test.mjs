// Controller-friendly menus (Couch Commander) are on the Updates page and the roadmap.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { BUILT_IN_UPDATES } from '../updates.js';
import update from '../updates/couch-commander.js';
import item from '../roadmap/controller-menus.js';

test('the update is on the Updates page', () => {
  assert.ok(BUILT_IN_UPDATES.includes(update));
  const text = [update.name, update.summary, ...update.items].join(' ');
  for (const word of ['controller', 'ring', 'LB', 'chat', 'pulling it out'])
    assert.ok(text.includes(word), `mentions ${word}`);
  assert.ok(!/marketplace|roblox/i.test(text));
});

test('the work is on the roadmap', () => {
  assert.ok(['working', 'done'].includes(item.status));
  assert.ok(item.title.length < 80 && item.text.length < 600);
});
