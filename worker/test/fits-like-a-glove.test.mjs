// Kept Roblox UI properties made real + B15 ragdoll deaths (Fits Like a Glove).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { BUILT_IN_UPDATES } from '../updates.js';
import update from '../updates/fits-like-a-glove.js';
import ui from '../roadmap/real-ui-properties.js';
import b15 from '../roadmap/b15-ragdolls.js';
import kept from '../roadmap/kept-ui-properties.js';

test('the update is on the Updates page', () => {
  assert.ok(BUILT_IN_UPDATES.includes(update));
  const text = [update.name, update.summary, ...update.items].join(' ');
  for (const word of ['AutomaticSize', 'TextTruncate', 'Interactable', 'HoverImage', 'ImageRectOffset', 'SliceCenter', 'B15'])
    assert.ok(text.includes(word), `mentions ${word}`);
  assert.ok(!/marketplace/i.test(text));
});

test('the work is on the roadmap', () => {
  assert.equal(ui.id, 'real-ui-properties');
  assert.equal(b15.id, 'b15-ragdolls');
  for (const item of [ui, b15]) {
    assert.ok(['working', 'done'].includes(item.status));
    assert.ok(item.title.length < 80 && item.text.length < 600);
  }
  // What's left of the old item no longer lists the ones that are done.
  assert.ok(!kept.text.startsWith('AutomaticSize'));
  assert.ok(kept.text.length < 600 && kept.status === 'planned');
});
