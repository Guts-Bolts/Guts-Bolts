// The hiring board (Communities > Jobs): worker/jobs.js; src/server/ServerJobs.cpp has the same rules.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { kJobOpen, kJobDays } from '../jobs.js';

const post = (extra = {}) => Object.assign({ kind: 'hiring', role: 'scripter', title: 'Need a scripter for a racing game',
  text: 'I have the map and cars done, I need someone to script laps and a leaderboard.', pay: 'bolts', bolts: 500 }, extra);

test('posting, listing, filtering and reading a post', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  let r = s.call(ann, 'job.post', post());
  assert.ok(r.ok, r.error);
  const id = r.post.id;
  assert.equal(r.post.open, true);
  assert.equal(r.post.by.name, 'ann');
  assert.ok(s.call(bob, 'job.post', post({ kind: 'forhire', role: 'modeler', title: 'Modeler for hire', text: 'I make low-poly cars and props, cheap and fast.', pay: 'talk' })).ok);
  const guest = s.user('c'.repeat(64));
  r = s.call(guest, 'job.list', {});
  assert.equal(r.total, 2);
  assert.equal(r.posts[0].title, 'Modeler for hire', 'newest first');
  assert.equal(r.posts[0].bolts, 0, 'Bolts only when paid in Bolts');
  assert.deepEqual(s.call(guest, 'job.list', { kind: 'hiring' }).posts.map((p) => p.id), [id]);
  assert.deepEqual(s.call(guest, 'job.list', { role: 'modeler' }).posts.map((p) => p.title), ['Modeler for hire']);
  assert.deepEqual(s.call(guest, 'job.list', { q: 'LEADERBOARD' }).posts.map((p) => p.id), [id]);
  r = s.call(guest, 'job.get', { id });
  assert.ok(r.ok, r.error);
  assert.equal(r.canEdit, false);
  assert.equal(r.apps, undefined);
});

test('the checks on a post, and the open-post limit', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  assert.match(s.call(ann, 'job.post', post({ kind: 'boss' })).error, /hiring or looking/);
  assert.match(s.call(ann, 'job.post', post({ role: 'wizard' })).error, /Pick a role/);
  assert.match(s.call(ann, 'job.post', post({ pay: 'cash' })).error, /how it's paid/);
  assert.match(s.call(ann, 'job.post', post({ bolts: 0 })).error, /how many Bolts/);
  assert.match(s.call(ann, 'job.post', post({ text: 'too short' })).error, /a bit more/);
  assert.match(s.call(s.user('c'.repeat(64)), 'job.post', post()).error, /Sign up/);
  const ids = [];
  for (let i = 0; i < kJobOpen; i++) ids.push(s.call(ann, 'job.post', post()).post.id);
  assert.match(s.call(ann, 'job.post', post()).error, /open posts at once/);
  assert.match(s.call(bob, 'job.close', { id: ids[0] }).error, /your own/);
  assert.match(s.call(bob, 'job.post', post({ id: ids[0] })).error, /your own/);
  assert.equal(s.call(ann, 'job.close', { id: ids[0] }).post.open, false);
  assert.ok(s.call(ann, 'job.post', post()).ok, 'room again');
  const r = s.call(ann, 'job.post', post({ id: ids[1], title: 'Need a scripter (paid in a share)', pay: 'share' }));
  assert.equal(r.post.title, 'Need a scripter (paid in a share)');
  assert.ok(r.post.edited > 0);
  assert.equal(s.call(ann, 'job.list', {}).total, kJobOpen);
  assert.ok(s.call(s.staff, 'job.close', { id: ids[2] }).ok, 'staff can close any post');
});

test('answering a post: only the poster reads the answers, one ring an hour, blocks and closed posts', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat'), dan = s.signUp('dan');
  const id = s.call(ann, 'job.post', post()).post.id;
  assert.match(s.call(ann, 'job.apply', { id, text: 'I could do it myself' }).error, /your own post/);
  assert.match(s.call(bob, 'job.apply', { id, text: 'hi' }).error, /a little more/);
  assert.ok(s.call(bob, 'job.apply', { id, text: 'I scripted two racing games, see my profile.' }).ok);
  assert.ok(s.call(bob, 'job.apply', { id, text: 'I scripted three racing games, see my profile.' }).ok, 'changing it');
  assert.ok(s.call(cat, 'job.apply', { id, text: 'I can help with the leaderboard part.' }).ok);
  const bells = (ann.notes || []).filter((n) => n.kind === 'job');
  assert.equal(bells.length, 1);
  assert.match(bells[0].text, /bob answered your post/);
  let r = s.call(ann, 'job.get', { id });
  assert.equal(r.apps.length, 2);
  assert.equal(r.apps[0].text, 'I scripted three racing games, see my profile.');
  assert.equal(r.post.answers, 2);
  r = s.call(bob, 'job.get', { id });
  assert.equal(r.apps, undefined);
  assert.equal(r.mine.text, 'I scripted three racing games, see my profile.');
  assert.equal(s.call(bob, 'job.mine', {}).applied[0].id, id);
  assert.ok(s.call(ann, 'block.add', { user: dan.id }).ok);
  assert.match(s.call(dan, 'job.apply', { id, text: 'Let me help you please' }).error, /can't answer/);
  assert.equal(s.call(dan, 'job.list', {}).total, 0, 'blocked people don\'t see each other\'s posts');
  s.jobs.get(id).until = Math.floor(Date.now() / 1000) - 1;
  assert.match(s.call(cat, 'job.apply', { id, text: 'Still looking for help?' }).error, /closed/);
  assert.equal(s.call(cat, 'job.list', {}).total, 0, 'posts close after ' + kJobDays + ' days');
  assert.equal(s.call(ann, 'job.mine', {}).posts[0].open, false);
  s.jobs = null;   // as if the server started again
  assert.equal(s.call(ann, 'job.get', { id }).apps.length, 2);
});
