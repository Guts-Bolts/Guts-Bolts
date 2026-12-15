// Staff change the Assembly Line's rewards: Bolts and free catalog items (worker/assembly-line.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kStationXp, mainReward, clubReward, runOf, runAfter, kRewardBoltsMax } from '../assembly-line.js';

const thisRun = () => runOf(Math.floor(Date.now() / 1000));
const join = (u, tier) => { u.subs = { sub_test: { tier, at: 1 } }; };
const hat = (s, name, extra = {}) => s.addGame(s.staff, name, Object.assign({ kind: 'hat', price: 300 }, extra));

test('only staff can see or change the rewards', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  assert.equal(s.call(ann, 'admin.lineRewards').ok, false);
  assert.equal(s.call(ann, 'admin.lineRewardSave', { run: thisRun(), lane: 'main', station: 1, bolts: 999 }).ok, false);
  assert.equal(s.call(ann, 'line.get').canEdit, false);
  assert.equal(s.call(s.staff, 'line.get').canEdit, true);
  const r = s.call(s.staff, 'admin.lineRewards');
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.runs.map((x) => x.run), [thisRun(), runAfter(thisRun())], 'this month and next month');
  assert.equal(r.runs[0].list.length, 30);
  assert.equal(r.runs[0].list[0].main.bolts, mainReward(1).bolts);
  assert.equal(r.runs[0].list[0].main.changed, false);
  assert.equal(r.runs[0].list[4].club.need, clubReward(5).need);
  assert.equal(runAfter('2026-12'), '2027-01');
  assert.equal(runAfter('2027-01'), '2027-02');
});

test('staff set a station\'s Bolts and a hat; people get the hat once when they collect', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const h = hat(s, 'Gear Crown');
  let r = s.call(s.staff, 'admin.lineRewardSave', { run: thisRun(), lane: 'main', station: 2, bolts: 50, item: h.id });
  assert.ok(r.ok, r.error);
  assert.equal(r.runs[0].list[1].main.bolts, 50);
  assert.equal(r.runs[0].list[1].main.normal, mainReward(2).bolts);
  assert.equal(r.runs[0].list[1].main.item.name, 'Gear Crown');
  assert.ok(r.runs[0].list[1].main.changed);
  assert.ok(s.staffLog.some((x) => x.action === 'line' && x.text.includes('Gear Crown')), 'it goes in the staff log');
  // Everyone sees it on the track.
  const st = s.call(ann, 'line.get').line.list[1];
  assert.equal(st.main.bolts, 50);
  assert.equal(st.main.item.id, h.id);
  assert.equal(st.main.changed, undefined);
  // Collecting it.
  s.giveXp(ann, kStationXp * 2, 'upload');
  const before = s.balance(ann), sales = h.sales;
  r = s.call(ann, 'line.collect', { lane: 'main', station: 2 });
  assert.ok(r.ok, r.error);
  assert.equal(r.got, 50);
  assert.deepEqual(r.items, [{ id: h.id, name: 'Gear Crown' }]);
  assert.equal(s.balance(ann), before + 50);
  assert.ok(ann.owned.includes(h.id), 'the hat is theirs');
  assert.equal(h.sales, sales + 1);
  assert.equal(s.call(ann, 'line.collect', { lane: 'main', station: 2 }).ok, false, 'once');
  // Someone who already owns it just gets the Bolts.
  bob.owned.push(h.id);
  s.giveXp(bob, kStationXp * 2, 'upload');
  r = s.call(bob, 'line.collect', {});
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.items, []);
  assert.equal(bob.owned.filter((x) => x === h.id).length, 1);
});

test('a station with only an item can be collected; the Boltworks Line keeps its tier', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const h = hat(s, 'Turbo Visor');
  assert.ok(s.call(s.staff, 'admin.lineRewardSave', { run: thisRun(), lane: 'club', station: 5, bolts: 0, item: String(h.num) }).ok, 'the item number works too');
  s.giveXp(ann, kStationXp * 5, 'upload');
  join(ann, 'bwc');
  assert.equal(s.call(ann, 'line.collect', { lane: 'club', station: 5 }).ok, false, 'station 5 still needs Turbo');
  join(ann, 'tbc');
  const before = s.balance(ann);
  const r = s.call(ann, 'line.collect', { lane: 'club', station: 5 });
  assert.ok(r.ok, r.error);
  assert.equal(r.got, 0);
  assert.equal(s.balance(ann), before);
  assert.deepEqual(r.items, [{ id: h.id, name: 'Turbo Visor' }]);
});

test('what staff can\'t do: Limited items, things outside the catalog, odd Bolts, old runs', () => {
  const s = makeServer();
  const run = thisRun();
  const lim = hat(s, 'Golden Bolt', { limited: true, stock: 5, copies: [] });
  const game = s.addGame(s.staff, 'A Game');
  const save = (args) => s.call(s.staff, 'admin.lineRewardSave', Object.assign({ run, lane: 'main', station: 1, bolts: 10 }, args));
  assert.match(save({ item: lim.id }).error, /Limited/);
  assert.equal(save({ item: game.id }).ok, false, 'a game isn\'t an item');
  assert.equal(save({ item: 'nope' }).ok, false);
  assert.equal(save({ bolts: -1 }).ok, false);
  assert.equal(save({ bolts: kRewardBoltsMax + 1 }).ok, false);
  assert.equal(save({ bolts: 2.5 }).ok, false);
  assert.equal(save({ bolts: 0 }).ok, false, 'a station needs something');
  assert.equal(save({ station: 31 }).ok, false);
  assert.equal(save({ lane: 'vip' }).ok, false);
  assert.equal(save({ run: '2020-01' }).ok, false, 'a run that\'s over');
  assert.equal(save({ run: '2099-01' }).ok, false, 'too far ahead');
  assert.ok(save({ run: runAfter(run), bolts: 77 }).ok, 'next month is fine');
  assert.equal(s.call(s.staff, 'admin.lineRewards').runs[1].list[0].main.bolts, 77);
  assert.equal(s.call(s.staff, 'line.get').line.list[0].main.bolts, mainReward(1).bolts, 'this month is unchanged');
});

test('reset puts the normal reward back; changes are saved', () => {
  const s = makeServer();
  const run = thisRun();
  assert.ok(s.call(s.staff, 'admin.lineRewardSave', { run, lane: 'main', station: 3, bolts: 400 }).ok);
  assert.equal(s.call(s.staff, 'line.get').line.list[2].main.bolts, 400);
  assert.equal(s.getMeta('linerewards', null).runs[run].main[3].bolts, 400, 'kept in the meta table');
  const r = s.call(s.staff, 'admin.lineRewardSave', { run, lane: 'main', station: 3, reset: true });
  assert.ok(r.ok, r.error);
  assert.equal(r.runs[0].list[2].main.changed, false);
  assert.equal(s.call(s.staff, 'line.get').line.list[2].main.bolts, mainReward(3).bolts);
});

test('a new month settles last month\'s Main Line with the rewards staff set for it', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  const h = hat(s, 'Old Cap');
  s.lineRewards().runs['2020-01'] = { main: { 2: { bolts: 200, item: h.id } } };
  ann.line = { run: '2020-01', xp: kStationXp * 2, main: [1], club: [], plaques: [] };
  const before = s.balance(ann);
  s.call(ann, 'line.get');
  assert.equal(s.balance(ann), before + 200);
  assert.ok(ann.owned.includes(h.id));
});
