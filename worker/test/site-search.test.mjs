// Site search (sitesearch.js): the search box at the top of every page looks through games,
// catalog items, people, groups, videos, audio, art, forum threads and courses at once, and
// never shows anything private, unlisted or waiting for a staff check.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { searchScore, searchWords, SEARCH_KINDS } from '../sitesearch.js';

const guest = (s) => s.user('c'.repeat(64));
const kinds = (r) => r.groups.map((g) => g.kind);
const titles = (r, kind) => ((r.groups.find((g) => g.kind === kind) || { results: [] }).results).map((x) => x.title);

test('scoring: whole name, then start, then a word, then anywhere; every word must be there', () => {
  assert.deepEqual(searchWords('  Big   OBBY '), ['big', 'obby']);
  assert.equal(searchScore('Obby', '', 'obby'), 100);
  assert.equal(searchScore('Obby Tower', '', 'obby'), 70);
  assert.equal(searchScore('Mega Obby', '', 'obby'), 50);
  assert.equal(searchScore('Megaobby', '', 'obby'), 30);
  assert.equal(searchScore('Tower of the obby', '', 'obby tower'), 25);
  assert.equal(searchScore('Tower', 'a fun obby', 'obby'), 10);
  assert.equal(searchScore('Tower', 'climb it', 'obby'), 0);
  assert.equal(searchScore('Obby', '', 'obby tower'), 0, 'every word has to be there');
});

test('one search finds games, people, groups and forum threads together', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), dragonfan = s.signUp('dragonfan');
  s.addGame(ann, 'Dragon Race', { plays: 10 });
  s.addGame(ann, 'Race of the Dragon', { plays: 500 });
  s.groups.set('g-drag', { id: 'g-drag', name: 'Dragon Club', description: '', owner: ann.id, created: 1, members: { [ann.id]: 'Owner' } });
  s.forum.set('t-1', { id: 't-1', board: 'general', title: 'Best dragon games?', by: ann.id, last: 5, posts: [{ by: ann.id, text: 'hi' }] });
  const r = s.call(guest(s), 'search.all', { q: 'dragon' });
  assert.ok(r.ok, r.error);
  assert.deepEqual(kinds(r).filter((k) => ['games', 'people', 'groups', 'forum'].includes(k)), ['games', 'people', 'groups', 'forum']);
  assert.deepEqual(titles(r, 'games'), ['Dragon Race', 'Race of the Dragon'], 'starts-with beats more plays');
  assert.deepEqual(titles(r, 'people'), ['dragonfan']);
  assert.ok(titles(r, 'groups').includes('Dragon Club'));
  assert.deepEqual(titles(r, 'forum'), ['Best dragon games?']);
  const g = r.groups.find((x) => x.kind === 'games').results[0];
  assert.match(g.href, /^#\/game\//);
  assert.equal(dragonfan.userId > 0, true);
  assert.equal(r.groups.find((x) => x.kind === 'people').results[0].href, '#/user/' + dragonfan.userId);
});

test('never shows private, friends-only, pending, Exclusive or too-gory things', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  s.addGame(ann, 'Secret Base', { access: 'private' });
  s.addGame(ann, 'Secret Friends', { access: 'friends' });
  s.addGame(ann, 'Secret Pending', { review: 'pending' });
  s.addGame(ann, 'Secret Gore', { rating: 'extreme' });
  s.addGame(ann, 'Secret Exclusive', { exclusive: true });
  s.addGame(ann, 'Secret Shown');
  s.addGame(ann, 'Secret Hat', { kind: 'hat', price: 5 });
  s.addGame(ann, 'Secret Promo Hat', { kind: 'hat', promoOnly: true });
  s.addGame(ann, 'Secret Song', { kind: 'audio', access: 'private' });
  s.addGame(ann, 'Secret Model', { kind: 'model' });
  bob.ratingLimit = 'mild';   // (their Settings > content level)
  const r = s.call(bob, 'search.all', { q: 'secret' });
  assert.ok(r.ok, r.error);
  assert.deepEqual(titles(r, 'games'), ['Secret Shown']);
  assert.deepEqual(titles(r, 'items'), ['Secret Hat']);
  assert.deepEqual(titles(r, 'audio'), []);
  assert.ok(!JSON.stringify(r).includes('Secret Model'), 'Library models are not in site search');
  // the friend can find the friends-only game
  ann.friends.push(bob.id); bob.friends.push(ann.id);
  assert.ok(titles(s.call(bob, 'search.all', { q: 'secret' }), 'games').includes('Secret Friends'));
});

test('banned people, blocked people and their threads stay out', () => {
  const s = makeServer();
  const ann = s.signUp('zebra1'), bob = s.signUp('zebra2'), cat = s.signUp('zebra3');
  cat.banned = true;
  bob.blocked = [ann.id];
  s.forum.set('t-z', { id: 't-z', board: 'general', title: 'zebra talk', by: ann.id, last: 1, posts: [{ by: ann.id, text: 'x' }] });
  assert.ok(s.blocks(bob, ann), 'the test blocks people the same way the server does');
  const r = s.call(bob, 'search.all', { q: 'zebra' });
  assert.deepEqual(titles(r, 'people'), ['zebra2']);
  assert.deepEqual(titles(r, 'forum'), []);
});

test('videos, art and courses: only public, checked, published ones', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  s.videoInit(); s.artInit(); s.academyInit();
  const vid = (id, extra) => s.videos.set(id, Object.assign({ id, title: 'Comet ' + id, tags: [], by: ann.id, state: 'ready', likes: [], views: 0, comments: [], at: 1, key: 'k' }, extra));
  vid('ok'); vid('wait', { review: 'pending' }); vid('up', { state: 'uploading' });
  const art = (id, extra) => s.art.set(id, Object.assign({ id, title: 'Comet art ' + id, tags: [], by: ann.id, faves: [], comments: [], at: 1 }, extra));
  art('a1'); art('a2', { review: 'pending' });
  const course = (id, extra) => s.courses.set(id, Object.assign({ id, title: 'Comet course ' + id, summary: '', by: ann.id, lessons: [{}], published: true }, extra));
  course('c1'); course('c2', { published: false }); course('c3', { lessons: [] });
  const r = s.call(bob, 'search.all', { q: 'comet' });
  assert.deepEqual(titles(r, 'videos'), ['Comet ok']);
  assert.deepEqual(titles(r, 'art'), ['Comet art a1']);
  assert.deepEqual(titles(r, 'courses'), ['Comet course c1']);
  assert.equal(r.groups.find((g) => g.kind === 'videos').results[0].href, '#/watch/ok');
});

test('limits: at least 2 letters, each caps results per kind, total says how many', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  for (let i = 0; i < 12; i++) s.addGame(ann, 'Kart ' + i, { plays: i });
  assert.match(s.call(ann, 'search.all', { q: 'k' }).error, /2 letters/);
  const r = s.call(ann, 'search.all', { q: 'kart' });
  const games = r.groups.find((g) => g.kind === 'games');
  assert.equal(games.results.length, 4);
  assert.equal(games.total, 12);
  assert.equal(games.results[0].title, 'Kart 11', 'same score: most plays first');
  assert.equal(s.call(ann, 'search.all', { q: 'kart', each: 50 }).groups[0].results.length, 10);
});

test('guests can search, and both servers know the request', () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  s.addGame(ann, 'Space Kart');
  assert.ok(s.call(guest(s), 'search.all', { q: 'space' }).ok);
  assert.equal(SEARCH_KINDS.length, 9);
  const cpp = readFileSync(new URL('../../src/server/ServerSiteSearch.cpp', import.meta.url), 'utf8');
  assert.match(cpp, /search\.all/);
  for (const [kind] of SEARCH_KINDS) assert.ok(cpp.includes('"' + kind + '"'), 'the C++ server has the ' + kind + ' kind too');
  const dispatch = readFileSync(new URL('../../src/server/Server.cpp', import.meta.url), 'utf8');
  assert.match(dispatch, /"search\.all"/);
});

test('the box suggests site pages from the first letters, and escapes what it draws', async () => {
  const { pageIndex, matchPages, listHtml } = await import('../../website/app/sitesearch.js');
  const index = pageIndex();
  assert.equal(matchPages(index, 'settings')[0].href, '#/settings');
  assert.equal(matchPages(index, 'robux')[0].title, 'Bolts', 'extra words find the right page');
  assert.equal(matchPages(index, 'catalog')[0].href, '#/catalog');
  assert.ok(matchPages(index, 'live').some((p) => p.href === '#/live'), 'Live is still findable inside Videos');
  assert.ok(!matchPages(index, 'staff').some((p) => p.href === '#/staff'), 'staff pages only for staff');
  assert.ok(matchPages(index, 'staff', 4, true).some((p) => p.href === '#/staff'));
  assert.ok(!index.some((p) => /radio|#\/image/.test(p.href)), 'no pages for products that were taken down');
  const out = listHtml('<b>', [], [{ kind: 'games', label: 'Games', results: [{ id: '1', title: '<img onerror=x>', sub: '"hi"', href: '#/game/1', pic: '' }] }], false);
  assert.ok(!out.includes('<img onerror'), 'titles are escaped');
  assert.match(out, /&lt;img onerror=x&gt;/);
  assert.match(out, /role="option"/);
  assert.match(out, /#\/search\?q=%3Cb%3E/);
});

test('the top bar: one search box, a More menu and an account menu instead of the third row', () => {
  const page = readFileSync(new URL('../../website/app/index.html', import.meta.url), 'utf8');
  assert.match(page, /<form class="topsearch"[^>]*role="search"/);
  assert.match(page, /class="ts-list" id="searchList" role="listbox"/);
  assert.match(page, /<details class="nav-more">/);
  assert.match(page, /<details class="acct-menu" id="acctMenu">/);
  assert.doesNotMatch(page, /<nav class="subnav">/);
  assert.match(page, /href="sitesearch\.css"/);
  const nav = page.slice(page.indexOf('<nav class="nav">'), page.indexOf('<details class="nav-more">'));
  assert.ok((nav.match(/<a /g) || []).length <= 10, 'at most 10 tabs in the main row');
  for (const gone of ['data-product="radio"', 'data-product="image"', 'data-product="live"']) assert.ok(!page.includes(gone), gone);
});
