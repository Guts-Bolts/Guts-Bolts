// The website side of missions, tournaments and watch parties (website/app/together.js): the small helpers.
import test from 'node:test';
import assert from 'node:assert/strict';
import { untilText, roundName, partyShould } from '../../website/app/together.js';

test('reset times read like a person would say them', () => {
  assert.equal(untilText(1000 + 30 * 60, 1000), '30 min');
  assert.equal(untilText(1000 + 5 * 3600, 1000), '5 hours');
  assert.equal(untilText(1000 + 3600, 1000), '1 hour');
  assert.equal(untilText(1000 + 4 * 86400, 1000), '4 days');
  assert.equal(untilText(0, 1000), '1 min');
});

test('bracket rounds are named from the end: final, semis, quarters', () => {
  assert.deepEqual([0, 1, 2, 3].map((i) => roundName(i, 4)), ['Round 1', 'Quarter-finals', 'Semi-finals', 'Final']);
  assert.equal(roundName(0, 1), 'Final');
});

test('a watch party keeps counting while it plays, and stays put while paused', () => {
  assert.equal(partyShould({ playing: true, should: 10 }, 5000, 7000), 12);
  assert.equal(partyShould({ playing: false, should: 10 }, 5000, 9000), 10);
  assert.equal(partyShould({ playing: true, should: 10 }, 5000, 4000), 10);
});
