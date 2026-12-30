// "Solid Footing": body bundles stand on the floor. A body made in Studio's Bundles window
// keeps each part's spot from the mannequin, so legs shorter or longer than normal used to
// leave the character floating or sunk into the ground. The game (Player::bundleFootLift,
// tests/BundleFeetTests.cpp) and the website's avatar (avatar3d.js bundleFootLift) move the
// whole body by as much as the legs miss the floor.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { bundleFootLift } from '../../website/app/avatar3d.js';

// A leg piece the way the website has it: its corners already placed (studs from the feet).
const leg = (bottom, top) => ({ mesh: { pos: [-0.25, bottom, 0, -0.25, (bottom + top) / 2, 0.2, -0.25, top, 0] } });

test('short legs move the avatar down, long legs move it up, by as much as they miss the floor', () => {
  assert.ok(Math.abs(bundleFootLift(leg(0.2, 0.8), leg(0.2, 0.8)) + 0.2) < 1e-9);
  assert.ok(Math.abs(bundleFootLift(leg(-0.3, 1.3), leg(-0.3, 1.3)) - 0.3) < 1e-9);
});

test('legs that reach the floor, no legs, or a hair off: not moved', () => {
  assert.equal(bundleFootLift(leg(0, 1), leg(0, 1)), 0);
  assert.equal(bundleFootLift(undefined, undefined), 0);
  assert.equal(bundleFootLift(leg(0.003, 1), leg(0.003, 1)), 0);
});

test('one bundle leg and one normal leg: nothing goes under the floor', () => {
  assert.equal(bundleFootLift(leg(0.2, 0.8), undefined), 0);   // (the normal leg already reaches it)
  assert.ok(Math.abs(bundleFootLift(leg(-0.2, 1.2), undefined) - 0.2) < 1e-9);
});

test('every built-in body bundle already stands on the floor (so it is never moved)', () => {
  const file = JSON.parse(readFileSync(new URL('../../assets/bundles/body-bundles.gbitems', import.meta.url), 'utf8'));
  for (const it of file.items) {
    let lowest = Infinity;
    for (const name of ['Left Leg', 'Right Leg']) {
      const p = it.bundle.body[name];
      for (let i = 1; i < p.v.length; i += 3) lowest = Math.min(lowest, p.pos[1] + p.v[i] * p.size[1]);
    }
    assert.ok(Math.abs(lowest) < 0.005, it.name + ': feet at ' + lowest.toFixed(3));
  }
});

test('Studio says where the feet are while making a body, and the update log says what changed', () => {
  const studio = readFileSync(new URL('../../src/editor/EditorBundles.cpp', import.meta.url), 'utf8');
  assert.match(studio, /studs %s the floor/);
  const update = readFileSync(new URL('../updates/solid-footing.js', import.meta.url), 'utf8');
  assert.match(update, /Solid Footing/);
  const road = readFileSync(new URL('../roadmap/bundle-feet-on-floor.js', import.meta.url), 'utf8');
  assert.match(road, /status: 'done'/);
});
