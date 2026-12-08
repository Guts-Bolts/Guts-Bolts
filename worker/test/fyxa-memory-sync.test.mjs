import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';

// Studio keeps Fyxa's notes in the account (src/editor/FyxaMemorySync.cpp): the title is the
// first line, then the note, tagged fyxa-studio, and it reads them back 100 at a time.
test('Fyxa Studio notes keep their title line and come back page by page', () => {
  const s = makeServer();
  const alice = s.signUp('alice');
  const made = s.call(alice, 'ai.memory.create', {
    content: 'Roads\nGrid roads, stone walls.', projectId: 'City', memoryType: 'project', tags: ['fyxa-studio'], importance: 3,
  });
  assert.ok(made.ok, made.error);
  const back = s.call(alice, 'ai.memory.list', { limit: 100, offset: 0 }).memories;
  assert.equal(back.length, 1);
  assert.equal(back[0].content, 'Roads\nGrid roads, stone walls.');
  assert.deepEqual(back[0].tags, ['fyxa-studio']);
  assert.equal(back[0].projectId, 'City');
  for (let i = 0; i < 4; i++) s.call(alice, 'ai.memory.create', { content: 'Note ' + i + '\nx', projectId: 'City', tags: ['fyxa-studio'] });
  const page1 = s.call(alice, 'ai.memory.list', { limit: 3, offset: 0 }).memories;
  const page2 = s.call(alice, 'ai.memory.list', { limit: 3, offset: 3 }).memories;
  assert.equal(page1.length + page2.length, 5);
  assert.equal(new Set([...page1, ...page2].map((m) => m.id)).size, 5);
});

test('deleting a Fyxa note twice says it is not found (Studio stops retrying)', () => {
  const s = makeServer();
  const alice = s.signUp('alice');
  const id = s.call(alice, 'ai.memory.create', { content: 'A\nb', projectId: 'P', tags: ['fyxa-studio'] }).memory.id;
  assert.equal(s.call(alice, 'ai.memory.delete', { memoryId: id }).ok, true);
  const again = s.call(alice, 'ai.memory.delete', { memoryId: id });
  assert.equal(again.ok, false);
  assert.match(again.error, /not found/);
});

test('the longest Studio note (160-letter title + 4096-letter note) comes back whole', () => {
  const s = makeServer();
  const alice = s.signUp('alice');
  const text = 't'.repeat(160) + '\n' + 'n'.repeat(4096);
  assert.ok(s.call(alice, 'ai.memory.create', { content: text, projectId: 'P', tags: ['fyxa-studio'] }).ok);
  assert.equal(s.call(alice, 'ai.memory.list', { limit: 100, offset: 0 }).memories[0].content, text);
});
