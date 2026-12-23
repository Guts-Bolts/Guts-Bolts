// Body sizes and the B6 / B15 choice on the Avatar page: both servers save them within the
// limits, older apps don't wipe them, and the website draws them.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { bodyChoices } from '../bodyscale.js';
import { BODY_SLIDERS, bodyScale, bodyStretch } from '../../website/app/bodyscale.js';

const read = (p) => readFileSync(new URL(p, import.meta.url), 'utf8');
const look = (more) => Object.assign({ head: [1, 2, 3], torso: [4, 5, 6], leftArm: [1, 1, 1], rightArm: [1, 1, 1], leftLeg: [1, 1, 1], rightLeg: [1, 1, 1] }, more);

test('sizes are saved inside the limits, and only what isn\'t normal', () => {
  const s = makeServer(), ann = s.signUp('ann');
  let r = s.call(ann, 'avatar.set', { avatar: look({ scale: { height: 105, width: 5, depth: 100, head: 9999, bodyType: 40, proportion: -3, wings: 7 }, rig: 'B15' }) });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.me.avatar.scale, { height: 105, width: 70, bodyType: 40 });
  assert.equal(r.me.avatar.rig, 'B15');
  r = s.call(ann, 'avatar.set', { avatar: look() });
  assert.deepEqual(r.me.avatar.scale, { height: 105, width: 70, bodyType: 40 }, 'an older app that sends no sizes keeps them');
  assert.equal(r.me.avatar.rig, 'B15');
  r = s.call(ann, 'avatar.set', { avatar: look({ scale: bodyScale(null), rig: 'B6' }) });
  assert.equal(r.me.avatar.scale, undefined, 'back to normal');
  assert.equal(r.me.avatar.rig, undefined);
  r = s.call(ann, 'avatar.set', { avatar: look({ scale: { height: 95.5, width: '80' }, rig: 'giant' }) });
  assert.ok(r.ok);
  assert.equal(r.me.avatar.scale, undefined, 'nonsense counts as normal');
});

test('an outfit remembers the sizes, and a profile shows them (what GetHumanoidDescriptionFromUserId reads)', () => {
  const s = makeServer(), ann = s.signUp('ann'), bob = s.signUp('bob');
  s.call(ann, 'avatar.set', { avatar: look({ scale: { height: 90 } }) });
  const saved = s.call(ann, 'outfit.save', { name: 'Tiny' });
  assert.ok(saved.ok, saved.error);
  s.call(ann, 'avatar.set', { avatar: look({ scale: { height: 100 } }) });
  const worn = s.call(ann, 'outfit.wear', { id: saved.outfits[0].id });
  assert.deepEqual(worn.me.avatar.scale, { height: 90 });
  const p = s.call(bob, 'profile', { id: String(ann.userId) });
  assert.ok(p.ok, p.error);
  assert.deepEqual(p.user.avatar.scale, { height: 90 });
  assert.ok(Array.isArray(p.wearing));
});

test('the website, both servers and the game agree on the limits', () => {
  const cpp = read('../../src/server/BodyScale.h'), game = read('../../src/scene/AvatarRules.cpp');
  for (const b of BODY_SLIDERS) {
    assert.match(cpp, new RegExp(`\\{"${b.key}", ${b.min}, ${b.max}, ${b.normal}\\}`), b.key + ' in the C++ server');
    const low = bodyChoices({ scale: { [b.key]: -1000 } }).scale?.[b.key] ?? b.normal;
    const high = bodyChoices({ scale: { [b.key]: 1000 } }).scale?.[b.key] ?? b.normal;
    assert.deepEqual([low, high], [b.min, b.max], b.key + ' in the worker');
  }
  const numbers = (name) => game.match(new RegExp(`BodyScale::${name}\\(\\) \\{ return \\{([^}]*)\\}`))[1].split(',').map((x) => Math.round(parseFloat(x) * 100));
  assert.deepEqual(numbers('playerMin'), BODY_SLIDERS.map((b) => b.min));
  assert.deepEqual(numbers('playerMax'), BODY_SLIDERS.map((b) => b.max));
  assert.match(read('../../src/server/Server.cpp'), /BodyScaleRules::choose\(a, me\.avatar, av\)/);
});

test('the picture is stretched like the game stretches the character', () => {
  assert.deepEqual(bodyStretch(null), { body: [1, 1, 1], head: 1 });
  const s = bodyStretch({ scale: { height: 100, width: 100, depth: 100, head: 100, bodyType: 100, proportion: 100 } });
  assert.ok(Math.abs(s.body[1] - 1.15) < 1e-9 && Math.abs(s.body[0] - 0.82) < 1e-9 && Math.abs(s.head - 0.95) < 1e-9);
  const app = read('../../website/app/app.js');
  assert.match(app, /data-body-size=/);
  assert.equal((app.match(/avatarToSave\(avatarDraft\)/g) || []).length, 2, 'Save and saving an outfit both send the sizes');
});
