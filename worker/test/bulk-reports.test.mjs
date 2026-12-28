// Staff bulk report review (0.8.4): tick many reports on the Staff page and close them at once
// (admin.closeReports), plus the grouped, filterable list in website/app/app.js reportsBox.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat'), dan = s.signUp('dan');
  // Three things reported: dan's account (twice, by two people), and two of dan's games.
  const g1 = s.addGame(dan, 'Spam Obby'), g2 = s.addGame(dan, 'Rude Tycoon');
  assert.ok(s.call(ann, 'report.send', { kind: 'user', id: String(dan.userId), reason: 'spam' }).ok);
  assert.ok(s.call(bob, 'report.send', { kind: 'user', id: String(dan.userId), reason: 'harassment', note: 'mean in chat' }).ok);
  assert.ok(s.call(ann, 'report.send', { kind: 'game', id: g1.id, reason: 'spam' }).ok);
  assert.ok(s.call(cat, 'report.send', { kind: 'game', id: g2.id, reason: 'inappropriate' }).ok);
  return { s, ann, bob, cat, dan };
}

test('staff close ticked reports together, and the same-thing reports close with them', () => {
  const { s, ann } = setup();
  const open = s.call(s.staff, 'admin.reports').reports;
  assert.equal(open.length, 4);
  const user = open.find((x) => x.kind === 'user'), game = open.find((x) => x.kind === 'game');
  const r = s.call(s.staff, 'admin.closeReports', { ids: [user.id, game.id, user.id], outcome: 'dismissed' });
  assert.ok(r.ok, r.error);
  assert.equal(r.closed, 3, 'both reports about the account, and one game');
  assert.equal(r.reports.length, 1, 'only the other game is still open');
  const closed = s.call(s.staff, 'admin.reports', { status: 'closed' }).reports;
  assert.equal(closed.length, 3);
  assert.ok(closed.every((x) => x.outcome === 'dismissed' && x.closedBy.name === 'Guts'));
  // The staff log has one line per thing closed.
  const log = s.call(s.staff, 'admin.log').log.filter((x) => x.action === 'report');
  assert.equal(log.length, 2);
  // Asking again for the same ones: nothing left to close.
  assert.match(s.call(s.staff, 'admin.closeReports', { ids: [user.id] }).error, /already closed/);
  assert.match(s.call(s.staff, 'admin.closeReports', { ids: [] }).error, /Tick some/);
  assert.match(s.call(s.staff, 'admin.closeReports', { ids: 'nope' }).error, /Tick some/);
  // Not staff: no.
  assert.ok(!s.call(ann, 'admin.closeReports', { ids: [r.reports[0].id] }).ok);
  // "done" is the default outcome.
  const last = s.call(s.staff, 'admin.closeReports', { ids: [r.reports[0].id] });
  assert.ok(last.ok);
  assert.equal(s.call(s.staff, 'admin.reports', { status: 'closed' }).reports[0].outcome, 'done');
});

test('one at a time still works the same', () => {
  const { s } = setup();
  const user = s.call(s.staff, 'admin.reports').reports.find((x) => x.kind === 'user');
  const r = s.call(s.staff, 'admin.closeReport', { id: user.id, outcome: 'done' });
  assert.ok(r.ok);
  assert.equal(r.reports.length, 2);
});

test('the Staff page groups, filters and ticks reports', () => {
  const app = read('website/app/app.js');
  assert.match(app, /function reportsBox\(rep, closed, kind = ''\)/);
  assert.match(app, /data-report-tick/);
  assert.match(app, /data-report-all/);
  assert.match(app, /call\('admin\.closeReports', \{ ids, outcome: d\.outcome \}\)/);
  assert.match(app, /reportsBox\(rep, closed, params\.get\('kind'\) \|\| ''\)/);
  // The home server has it too.
  const cpp = read('src/server/ServerSafety.cpp');
  assert.match(cpp, /json GbServer::closeReports\(/);
  assert.match(read('src/server/Server.cpp'), /name == "admin\.closeReports"/);
});
