// "[ Content Deleted ]": a game staff took down and a deleted user look the same to everyone
// but staff, on the site and on the public pages. Only staff still see what's really there.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { build } from '../seo.js';

test('a taken-down game answers GAME_DELETED to everyone but staff, by number or old text ID', () => {
  const s = makeServer();
  const maker = s.signUp('maker'), guest = s.user('e'.repeat(64));
  const g = s.addGame(maker, 'Gone Game');
  assert.ok(s.call(s.staff, 'admin.takedown', { id: g.id, reason: 'other' }).ok);
  for (const who of [maker, guest]) {
    const r = s.call(who, 'asset.info', { id: String(g.num) });
    assert.equal(r.ok, false);
    assert.equal(r.code, 'GAME_DELETED');
    assert.match(r.error, /\[ Content Deleted \]/);
  }
  assert.match(s.call(maker, 'get', { id: g.id }).error, /Content Deleted/);
  const staff = s.call(s.staff, 'asset.info', { id: g.id });
  assert.ok(staff.ok, staff.error);
  assert.equal(staff.asset.takedown.reasonText, 'Breaks the rules');
});

test('its public page is a [ Content Deleted ] page that search engines drop', async () => {
  const s = makeServer();
  const maker = s.signUp('maker');
  const g = s.addGame(maker, 'Gone Game');
  s.call(s.staff, 'admin.takedown', { id: g.id, reason: 'other' });
  const r = await build(async (req) => s.seoAsk(req), '/games/' + g.id);
  assert.equal(r.status, 410);
  assert.match(r.html, /\[ Content Deleted \]/);
  assert.match(r.html, /This game has been deleted/);
  assert.match(r.html, /<meta name="robots" content="noindex">/);
  assert.doesNotMatch(r.html, /Gone Game/);
});

test('staff still see a deleted user\'s profile, marked deleted; everyone else sees USER_DELETED', () => {
  const s = makeServer();
  const alice = s.signUp('alice'), bob = s.signUp('bob');
  bob.banned = true; s.saveUser(bob);
  assert.equal(s.call(alice, 'profile', { id: String(bob.userId) }).code, 'USER_DELETED');
  const r = s.call(s.staff, 'profile', { id: String(bob.userId) });
  assert.ok(r.ok, r.error);
  assert.equal(r.user.deleted, true);
  assert.equal(r.user.name, 'bob');
});

test('a deleted user\'s public page is [ Content Deleted ] too', async () => {
  const s = makeServer();
  const bob = s.signUp('bob');
  bob.banned = true; s.saveUser(bob);
  const r = await build(async (req) => s.seoAsk(req), '/users/' + bob.userId);
  assert.equal(r.status, 410);
  assert.match(r.html, /This user has been deleted/);
});

test('voting can\'t reach a taken-down game either, not even for its creator', () => {
  const s = makeServer();
  const maker = s.signUp('maker'), fan = s.signUp('fan');
  const g = s.addGame(maker, 'Gone Game');
  fan.played = [g.id]; s.saveUser(fan);
  s.call(s.staff, 'admin.takedown', { id: g.id, reason: 'scam', note: 'secret note' });
  for (const who of [maker, fan]) {
    const r = s.call(who, 'game.vote', { id: g.id, vote: 1 });
    assert.equal(r.ok, false);
    assert.match(r.error, /Content Deleted/);
    assert.equal(r.asset, undefined);
  }
});

test('the creator\'s profile doesn\'t list a taken-down game for anyone but staff', () => {
  const s = makeServer();
  const maker = s.signUp('maker'), fan = s.signUp('fan');
  const g = s.addGame(maker, 'Gone Game');
  s.call(s.staff, 'admin.takedown', { id: g.id, reason: 'other' });
  for (const who of [maker, fan]) assert.ok(!s.call(who, 'profile', { id: String(maker.userId) }).creations.some((a) => a.id === g.id));
  assert.ok(s.call(s.staff, 'profile', { id: String(maker.userId) }).creations.some((a) => a.id === g.id));
});
