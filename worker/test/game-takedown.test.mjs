// Staff take-downs for games (worker/game-takedown.js): a reason, an undo, a log entry each time,
// only staff, and nothing deleted.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';

function setup() {
  const s = makeServer();
  const maker = s.signUp('Maker');
  const player = s.signUp('Player1');
  const game = s.addGame(maker, 'Bait Game', { plays: 17 });
  return { s, maker, player, game };
}
const listed = (s, me, id) => s.call(me, 'list', { kind: 'game', limit: 100 }).assets.some((a) => a.id === id);

test('only staff can take a game down, and a reason is needed', () => {
  const { s, maker, player, game } = setup();
  assert.equal(s.call(player, 'admin.takedown', { id: game.id, reason: 'other' }).ok, false);
  assert.equal(s.call(maker, 'admin.takedown', { id: game.id, reason: 'other' }).ok, false);
  const noReason = s.call(s.staff, 'admin.takedown', { id: game.id, reason: 'because' });
  assert.equal(noReason.ok, false);
  assert.match(noReason.error, /reason/);
  assert.equal(s.call(s.staff, 'admin.takedown', { id: 'nope', reason: 'other' }).ok, false);
});

test('a taken-down game is hidden from everyone but staff but kept, and the creator is told why', () => {
  const { s, maker, player, game } = setup();
  assert.ok(listed(s, player, game.id));
  const r = s.call(s.staff, 'admin.takedown', { id: game.id, reason: 'misleading', note: 'There is nothing in it.' });
  assert.ok(r.ok, r.error);
  assert.equal(r.asset.takedown.reasonText, 'Empty or misleading game');
  assert.equal(r.asset.takedown.note, 'There is nothing in it.');
  // Players can't see, find, open or play it...
  assert.ok(!listed(s, player, game.id));
  assert.equal(s.call(player, 'asset.info', { id: game.id }).ok, false);
  assert.equal(s.call(player, 'asset.info', { id: String(game.num) }).ok, false);
  assert.match(s.call(player, 'get', { id: game.id }).error, /Content Deleted/);
  // Its creator can't either: only staff see it.
  assert.ok(!listed(s, maker, game.id));
  assert.equal(s.call(maker, 'asset.info', { id: game.id }).code, 'GAME_DELETED');
  // ...but nothing is gone: staff still see it, stats and all.
  assert.ok(listed(s, s.staff, game.id));
  assert.equal(s.assets.get(game.id).plays, 17);
  assert.ok(maker.notes.some((n) => n.about === game.id && /took down your game Bait Game/.test(n.text) && /nothing in it/.test(n.text) && /Only staff can see it now/.test(n.text)));
  // Taking it down twice says so.
  assert.equal(s.call(s.staff, 'admin.takedown', { id: game.id, reason: 'other' }).ok, false);
  // It can't sneak back through the upload check either.
  assert.equal(s.call(s.staff, 'admin.review', { id: game.id, ok: true }).ok, false);
});

test('a featured game stops being featured when it is taken down', () => {
  const { s, game } = setup();
  assert.ok(s.call(s.staff, 'admin.feature', { id: game.id, on: true }).ok);
  s.call(s.staff, 'admin.takedown', { id: game.id, reason: 'other' });
  assert.ok(!s.assets.get(game.id).featured);
});

test('undo puts the game back exactly as it was, and both steps are in the staff log', () => {
  const { s, maker, player, game } = setup();
  s.call(s.staff, 'admin.takedown', { id: game.id, reason: 'scam', note: 'Fake free Bolts' });
  const list = s.call(s.staff, 'admin.takedowns', {});
  assert.ok(list.ok, list.error);
  assert.deepEqual(list.games.map((g) => g.id), [game.id]);
  assert.equal(list.games[0].takenDownBy.name, 'Guts');
  assert.equal(s.call(player, 'admin.takedowns', {}).ok, false);
  assert.equal(s.call(maker, 'admin.restore', { id: game.id }).ok, false);   // (not staff)
  const r = s.call(s.staff, 'admin.restore', { id: game.id });
  assert.ok(r.ok, r.error);
  assert.equal(r.asset.takedown, undefined);
  assert.equal(r.asset.review, undefined);
  assert.ok(listed(s, player, game.id));
  assert.equal(s.call(s.staff, 'admin.restore', { id: game.id }).ok, false);   // already back up
  assert.deepEqual(s.call(s.staff, 'admin.takedowns', {}).games, []);
  const log = s.call(s.staff, 'admin.log', {}).log;
  assert.equal(log[0].action, 'restore');
  assert.match(log[0].text, /Bait Game/);
  assert.equal(log[1].action, 'takedown');
  assert.match(log[1].text, /Scamming or phishing: "Fake free Bolts"/);
  assert.equal(log[1].about.id, maker.id);
  assert.ok(maker.notes.some((n) => /back up/.test(n.text)));
});

test('a game on the start-up list comes down once when the server starts, and an undo sticks', async () => {
  const { START_TAKEDOWNS } = await import('../game-takedown.js');
  const { s, maker, player } = setup();
  const id = 'game-820d1da08d';   // "I lied, theres no game.", which the owner asked to take down
  assert.ok(START_TAKEDOWNS.some((t) => t.id === id));
  const old = s.addGame(maker, 'Old Text ID Game');
  s.assets.delete(old.id);
  old.id = id;
  s.assets.set(id, old);
  s.saveAsset(old);
  s.flush();
  s.takedownsAtStart();
  s.flush();
  assert.equal(s.assets.get(id).review, 'removed');
  assert.ok(!listed(s, player, id));
  assert.equal(s.call(s.staff, 'admin.log', {}).log[0].by.name, 'System');
  // Staff undo it: the next start leaves it alone.
  assert.ok(s.call(s.staff, 'admin.restore', { id }).ok);
  s.takedownsAtStart();
  assert.equal(s.assets.get(id).review, undefined);
});
