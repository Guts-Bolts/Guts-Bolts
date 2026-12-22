// Profile rewards from the Assembly Line: Showcase backgrounds, avatar decorations and emojis (worker/cosmetics.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kStationXp, runOf, runAfter } from '../assembly-line.js';
import { COSMETICS, LINE_SLOTS, EMOJI_IDS, builtinCosmetic, cosmeticOf } from '../cosmetics.js';
import { REACTIONS, toggleReaction, reactionList } from '../server.js';
import { BACKGROUNDS, DECORATIONS, EMOJIS, cosmeticChip, emojiFace } from '../../website/app/cosmetics.js';

const thisRun = () => runOf(Math.floor(Date.now() / 1000));
const join = (u, tier) => { u.subs = { sub_test: { tier, at: 1 } }; };
const stationWith = (lane, kind) => Number(Object.keys(LINE_SLOTS[lane]).find((n) => LINE_SLOTS[lane][n][0] === kind));

test('every profile reward has a unique id, a kind and a name', () => {
  const ids = new Set();
  for (const c of COSMETICS) {
    assert.ok(c.id && c.kind && c.name, JSON.stringify(c));
    assert.ok(!ids.has(c.id), 'unique: ' + c.id);
    ids.add(c.id);
  }
  assert.ok(COSMETICS.filter((c) => c.kind === 'background').length >= 6);
});

test('the website can draw every one of them', () => {
  for (const c of COSMETICS.filter((x) => x.kind === 'background')) {
    assert.ok(BACKGROUNDS[c.id] && /background/.test(BACKGROUNDS[c.id].css), 'art for ' + c.id);
    assert.ok(['#fff', '#111'].includes(BACKGROUNDS[c.id].ink));
    assert.ok(!/url\(/.test(BACKGROUNDS[c.id].css), 'no pictures to load');
  }
  for (const c of COSMETICS.filter((x) => x.kind === 'decoration')) assert.ok(DECORATIONS[c.id] && /border/.test(DECORATIONS[c.id].css), 'art for ' + c.id);
  assert.deepEqual([...new Set(COSMETICS.map((c) => c.kind))].sort(), ['background', 'decoration', 'emoji']);
  for (const id of EMOJI_IDS) assert.ok(EMOJIS[id] && emojiFace(id).includes('<svg'), 'art for ' + id);
  assert.equal(emojiFace('🔥'), '🔥', 'normal emoji stay text');
  assert.equal(emojiFace('<b>'), '&lt;b&gt;');
  const chip = cosmeticChip({ id: 'bg-foundry', kind: 'background', name: '<b>Foundry</b>' });
  assert.ok(chip.includes('cos-bg-bg-foundry') && chip.includes('&lt;b&gt;'), 'names are escaped');
  assert.equal(cosmeticChip({ id: 'bad id"', name: 'x' }), '', 'odd ids are left out');
});

test('the built-in slots give a different background every month, and two slots differ', () => {
  const main = stationWith('main', 'background'), club = stationWith('club', 'background');
  const seen = new Set();
  for (const run of ['2026-12', '2027-01', '2027-02', '2027-03']) {
    const a = builtinCosmetic(run, 'main', main), b = builtinCosmetic(run, 'club', club);
    assert.equal(cosmeticOf(a).kind, 'background');
    assert.notEqual(a, b, 'the two lanes give different ones in ' + run);
    seen.add(a);
  }
  assert.equal(seen.size, 4, 'a new one each month');
  assert.equal(builtinCosmetic('2026-12', 'main', 1), '', 'most stations have none');
  assert.equal(builtinCosmetic('nonsense', 'main', main), '');
});

test('reaching the station gives the background once, and you can show it on your profile', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const n = stationWith('main', 'background'), id = builtinCosmetic(thisRun(), 'main', n);
  let line = s.call(ann, 'line.get').line;
  assert.equal(line.list[n - 1].main.cosmetic.id, id, 'the track shows it');
  assert.equal(line.list[n - 1].main.cosmetic.owned, false);
  // Not yours before you reach it.
  assert.equal(s.call(ann, 'cosmetics.equip', { kind: 'background', id }).ok, false);
  s.giveXp(ann, kStationXp * n, 'upload');
  const r = s.call(ann, 'line.collect', { lane: 'main', station: n });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.cosmetics, [{ id, kind: 'background', name: cosmeticOf(id).name }]);
  assert.ok(ann.notes.some((x) => x.text.includes(cosmeticOf(id).name)), 'they get told');
  assert.equal(s.call(ann, 'line.get').line.list[n - 1].main.cosmetic.owned, true);
  let mine = s.call(ann, 'cosmetics.get');
  assert.ok(mine.ok, mine.error);
  assert.deepEqual(mine.owned.map((c) => c.id), [id]);
  assert.deepEqual(mine.equipped, {});
  // Show it.
  const e = s.call(ann, 'cosmetics.equip', { kind: 'background', id });
  assert.ok(e.ok, e.error);
  assert.equal(e.equipped.background.id, id);
  assert.equal(s.call(bob, 'profile', { id: ann.id }).cosmetics.background.id, id, 'everyone sees it on the profile');
  assert.deepEqual(s.call(ann, 'profile', { id: bob.id }).cosmetics, {}, 'bob shows none');
  // Take it off.
  assert.deepEqual(s.call(ann, 'cosmetics.equip', { kind: 'background', id: '' }).equipped, {});
  assert.equal(s.call(bob, 'profile', { id: ann.id }).cosmetics.background, undefined);
  // Bob can't show one he hasn't earned, or a made-up one.
  assert.equal(s.call(bob, 'cosmetics.equip', { kind: 'background', id }).ok, false);
  assert.equal(s.call(bob, 'cosmetics.equip', { kind: 'background', id: 'bg-nope' }).ok, false);
  assert.equal(s.call(bob, 'cosmetics.equip', { kind: 'hat', id }).ok, false);
  bob.cosmetics = { own: [], background: id };   // even if it got into the account somehow
  assert.equal(s.call(ann, 'profile', { id: bob.id }).cosmetics.background, undefined, 'only ones you own show');
});

test('Main Line backgrounds are collected for you when the month ends; Boltworks Line ones need the club', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), cat = s.signUp('cat');
  const main = stationWith('main', 'background'), club = stationWith('club', 'background');
  const run = thisRun();
  s.giveXp(ann, kStationXp * main, 'upload');
  // The month ends before ann collects.
  ann.line.run = '2000-01';
  const later = builtinCosmetic('2000-01', 'main', main);
  s.lineOf(ann);
  assert.ok(ann.cosmetics.own.includes(later), 'collected for her at the end of the run');
  // Boltworks Line: only for members of the right tier.
  s.giveXp(cat, kStationXp * club, 'upload');
  const id = builtinCosmetic(run, 'club', club);
  assert.equal(s.call(cat, 'line.collect', { lane: 'club', station: club }).ok, false);
  join(cat, 'obc');
  const r = s.call(cat, 'line.collect', { lane: 'club', station: club });
  assert.ok(r.ok, r.error);
  assert.equal(r.cosmetics[0].id, id);
});

test('staff can put any profile reward on a station, or take a built-in one off', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const run = thisRun(), n = stationWith('main', 'background');
  let r = s.call(s.staff, 'admin.lineRewards');
  assert.ok(r.ok, r.error);
  assert.equal(r.cosmetics.length, COSMETICS.length, 'the editor gets the whole list');
  assert.equal(r.runs[0].list[n - 1].main.cosmetic.id, builtinCosmetic(run, 'main', n));
  assert.equal(r.runs[0].list[n - 1].main.cosmeticPick, '');
  assert.equal(r.runs[1].list[n - 1].main.normalCosmetic.id, builtinCosmetic(runAfter(run), 'main', n));
  // Put one on station 2.
  const pick = COSMETICS.find((c) => c.kind === 'background' && c.id !== builtinCosmetic(run, 'main', n)).id;
  r = s.call(s.staff, 'admin.lineRewardSave', { run, lane: 'main', station: 2, bolts: 0, item: '', cosmetic: pick });
  assert.ok(r.ok, r.error);
  assert.equal(r.runs[0].list[1].main.cosmetic.id, pick);
  assert.equal(r.runs[0].list[1].main.cosmeticPick, pick);
  assert.ok(s.staffLog.some((x) => x.action === 'line' && x.text.includes(cosmeticOf(pick).name)));
  // Take the built-in one off station n.
  r = s.call(s.staff, 'admin.lineRewardSave', { run, lane: 'main', station: n, bolts: 100, item: '', cosmetic: 'none' });
  assert.ok(r.ok, r.error);
  assert.equal(r.runs[0].list[n - 1].main.cosmetic, null);
  // Nothing at all is refused; a made-up reward is refused.
  assert.equal(s.call(s.staff, 'admin.lineRewardSave', { run, lane: 'main', station: 3, bolts: 0, item: '', cosmetic: 'none' }).ok, false);
  assert.equal(s.call(s.staff, 'admin.lineRewardSave', { run, lane: 'main', station: 3, bolts: 5, item: '', cosmetic: 'bg-nope' }).ok, false);
  assert.equal(s.call(ann, 'admin.lineRewardSave', { run, lane: 'main', station: 3, bolts: 5, cosmetic: pick }).ok, false, 'staff only');
  // People get what staff set.
  s.giveXp(ann, kStationXp * n, 'upload');
  r = s.call(ann, 'line.collect', {});
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.cosmetics.filter((c) => c.kind === 'background').map((c) => c.id), [pick], 'station 2\'s, and none from station ' + n);
  // Putting it back brings the built-in one back.
  r = s.call(s.staff, 'admin.lineRewardSave', { run, lane: 'main', station: n, reset: true });
  assert.equal(r.runs[0].list[n - 1].main.cosmetic.id, builtinCosmetic(run, 'main', n));
  void bob;
});

test('guests and people who aren\'t signed up can\'t collect or show them', () => {
  const s = makeServer();
  const guest = s.user('c'.repeat(64));
  assert.equal(s.call(guest, 'cosmetics.get').ok, false);
  assert.equal(s.call(guest, 'cosmetics.equip', { kind: 'background', id: COSMETICS[0].id }).ok, false);
});

test('avatar decorations: earned at their stations, shown around your avatar on your profile', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const run = thisRun(), main = stationWith('main', 'decoration'), club = stationWith('club', 'decoration');
  assert.ok(main && club, 'both lanes give one');
  const id = builtinCosmetic(run, 'main', main), clubId = builtinCosmetic(run, 'club', club);
  assert.equal(cosmeticOf(id).kind, 'decoration');
  assert.notEqual(id, clubId, 'the two lanes give different ones');
  assert.notEqual(builtinCosmetic(runAfter(run), 'main', main), id, 'a new one next month');
  s.giveXp(ann, kStationXp * main, 'upload');
  let r = s.call(ann, 'line.collect', { lane: 'main', station: main });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.cosmetics.map((c) => c.kind), ['decoration']);
  // A background can't go in the decoration slot, or the other way round.
  assert.equal(s.call(ann, 'cosmetics.equip', { kind: 'background', id }).ok, false);
  r = s.call(ann, 'cosmetics.equip', { kind: 'decoration', id });
  assert.ok(r.ok, r.error);
  assert.equal(r.equipped.decoration.id, id);
  assert.equal(s.call(bob, 'profile', { id: ann.id }).cosmetics.decoration.id, id, 'everyone sees it');
  // Both at once.
  const bg = COSMETICS.find((c) => c.kind === 'background').id;
  ann.cosmetics.own.push(bg);
  s.call(ann, 'cosmetics.equip', { kind: 'background', id: bg });
  assert.deepEqual(Object.keys(s.call(bob, 'profile', { id: ann.id }).cosmetics).sort(), ['background', 'decoration']);
  assert.deepEqual(Object.keys(s.call(ann, 'cosmetics.equip', { kind: 'decoration', id: '' }).equipped), ['background'], 'taking one off leaves the other');
});

test('emojis: earned on the line, then usable as reactions next to the normal ones', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const run = thisRun(), n = stationWith('main', 'emoji');
  const emo = builtinCosmetic(run, 'main', n);
  assert.ok(EMOJI_IDS.includes(emo));
  assert.ok(EMOJI_IDS.every((id) => !REACTIONS.includes(id)));
  assert.deepEqual(s.meJson(ann).emojis, [], 'none yet');
  const th = s.call(bob, 'forum.post', { board: 'games', title: 'My build', text: 'Look at it' });
  assert.ok(th.ok, th.error);
  const thread = th.thread.id, post = th.posts[0].id;
  let r = s.call(ann, 'forum.react', { thread, post, emoji: emo });
  assert.equal(r.ok, false, 'not before she earns it');
  assert.match(r.error, /Assembly Line/);
  assert.deepEqual(s.call(ann, 'forum.thread', { thread }).reactions, REACTIONS, 'her picker has only the normal ones');
  s.giveXp(ann, kStationXp * n, 'upload');
  r = s.call(ann, 'line.collect', { lane: 'main', station: n });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.me.emojis, [emo], 'her account says she can use it');
  assert.deepEqual(s.call(ann, 'forum.thread', { thread }).reactions, [...REACTIONS, emo]);
  r = s.call(ann, 'forum.react', { thread, post, emoji: emo });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.reactions, [{ emoji: emo, count: 1, mine: true }]);
  assert.deepEqual(s.call(bob, 'forum.thread', { thread }).posts[0].reactions, [{ emoji: emo, count: 1, mine: false }], 'everyone sees it');
  assert.equal(s.call(bob, 'forum.react', { thread, post, emoji: emo }).ok, false, 'bob can\'t add it');
  assert.ok(s.call(bob, 'forum.react', { thread, post, emoji: '🔥' }).ok, 'the normal ones still work for everyone');
  r = s.call(ann, 'forum.react', { thread, post, emoji: emo });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.reactions.map((x) => x.emoji), ['🔥'], 'she can take hers back');
  assert.equal(s.call(ann, 'forum.react', { thread, post, emoji: 'emo-nope' }).ok, false);
});

test('toggleReaction: earned emojis need `earned` to add, never to take back', () => {
  const m = {};
  assert.notEqual(toggleReaction(m, 'emo-bolt', 'a'), '');
  assert.equal(toggleReaction(m, 'emo-bolt', 'a', true), '');
  assert.deepEqual(reactionList(m.reacts, 'a'), [{ emoji: 'emo-bolt', count: 1, mine: true }]);
  assert.equal(toggleReaction(m, 'emo-bolt', 'a'), '', 'taking it back needs nothing');
  assert.equal(m.reacts, undefined);
  assert.notEqual(toggleReaction(m, 'javascript:x', 'a', true), '', 'only real ids');
});
