// Creator portfolios (#/user/<number>/portfolio, website/app/portfolio.js): one public page of what
// someone made. It reads profile, video.list, art.list and academy.list with by, so these tests
// check the page's own sorting and that those requests only show the viewer what's public.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { portfolioSkills, portfolioParts, publicOnly } from '../../website/app/portfolio.js';

const LIBRARY = ['model', 'audio', 'decal', 'plugin', 'animation'];

test('skills come from what they made, most first', () => {
  const skills = portfolioSkills({
    creations: [{ kind: 'game' }, { kind: 'game' }, { kind: 'model' }, { kind: 'hat' }, { kind: 'shirt' }, { kind: 'audio' }],
    videos: [{}, {}, {}], art: [{}], courses: [{ topic: 'scripting' }],
  }, { scripting: 'Scripting' });
  assert.deepEqual(skills.map((s) => s.name), ['Video', 'Game making', 'Item design', '3D modeling', 'Art', 'Music and sound', 'Scripting', 'Teaching']);
  assert.equal(skills.find((s) => s.name === 'Video').count, 3);
  assert.deepEqual(portfolioSkills({}), [], 'nothing made, no skills');
});

test('creations split into games, items and Library things; private and unchecked ones stay off', () => {
  const all = [{ id: 'g', kind: 'game' }, { id: 'h', kind: 'hat' }, { id: 'm', kind: 'model' }, { id: 'p', kind: 'game', access: 'private' },
    { id: 'f', kind: 'game', access: 'friends' }, { id: 'r', kind: 'shirt', review: 'pending' }];
  const pub = publicOnly(all);
  assert.deepEqual(pub.map((a) => a.id), ['g', 'h', 'm']);
  const parts = portfolioParts(pub, LIBRARY);
  assert.deepEqual(parts.games.map((a) => a.id), ['g']);
  assert.deepEqual(parts.items.map((a) => a.id), ['h']);
  assert.deepEqual(parts.library.map((a) => a.id), ['m']);
});

test('what the page reads: someone\'s public games, and lists by their number', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  s.addGame(ann, 'Ann Racer');
  s.addGame(ann, 'Secret Thing', { access: 'private' });
  const r = s.call(bob, 'profile', { id: String(ann.userId) });
  assert.ok(r.ok, r.error);
  assert.deepEqual(publicOnly(r.creations).map((a) => a.name), ['Ann Racer'], 'others never see private games');
  for (const op of ['video.list', 'art.list', 'academy.list']) {
    const l = s.call(bob, op, { by: ann.userId });
    assert.ok(l.ok, op + ': ' + l.error);
    assert.equal(l.total, 0, op + ' by their number works (nothing made yet)');
  }
});

test('the profile links to the portfolio, and the page is wired up', () => {
  const app = readFileSync(new URL('../../website/app/app.js', import.meta.url), 'utf8');
  const index = readFileSync(new URL('../../website/app/index.html', import.meta.url), 'utf8');
  assert.match(app, /import \{ portfolioPage \} from '\.\/portfolio\.js'/);
  assert.match(app, /tab === 'portfolio'/);
  assert.match(app, /href="#\/user\/\$\{u\.userId\}\/portfolio"/);
  assert.match(index, /href="portfolio\.css"/);
});
