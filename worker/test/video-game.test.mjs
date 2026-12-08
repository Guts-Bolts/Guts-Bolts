// "Play this game" under videos (worker/videos.js; src/server ServerVideoGameTests.cpp checks the C++
// server): the uploader links a public game by its link or number, everyone sees a button to play
// it on the watch page, the /videos/<id> page and the /embed/<id> player, and it hides itself when
// the game stops being public.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { videoGameRef } from '../videos.js';
import { build } from '../seo.js';

const read = (p) => readFileSync(new URL('../../' + p, import.meta.url), 'utf8');

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob');
  const obby = s.addGame(bob, 'Tower <Obby>', { thumb: 1, plays: 41 });
  const secret = s.addGame(bob, 'Secret', { access: 'friends' });
  s.videoInit();
  const v = { id: 'vid-play1', title: 'Beating the tower', text: '', cat: 'gaming', tags: [], secs: 60, at: 1790000000,
    by: ann.id, likes: [], views: 0, comments: [], state: 'ready', thumb: 1, key: 'k', w: 1280, h: 720, type: 'mp4' };
  s.videos.set(v.id, v);
  const edit = (args) => s.call(ann, 'video.edit', Object.assign({ id: v.id, title: v.title }, args));
  return { s, ann, bob, obby, secret, v, edit, ask: async (req) => s.seoAsk(req) };
}

test('a game box reads links and numbers the way people paste them', () => {
  assert.equal(videoGameRef(''), '');
  assert.equal(videoGameRef('   '), '');
  assert.equal(videoGameRef(undefined), '');
  assert.equal(videoGameRef('12'), '12');
  assert.equal(videoGameRef(12), '12');
  assert.equal(videoGameRef('#/game/12'), '12');
  assert.equal(videoGameRef('https://gutsandbolts.net/app/#/game/12'), '12');
  assert.equal(videoGameRef('https://gutsandbolts.net/games/12/'), '12');
  assert.equal(videoGameRef('#/game/12?tab=about'), '12');
  assert.equal(videoGameRef('<script>'), null);
  assert.equal(videoGameRef('two words'), null);
});

test('the uploader links a public game, and everyone sees it', () => {
  const { s, bob, obby, edit, v } = setup();
  const r = edit({ game: 'https://gutsandbolts.net/app/#/game/' + obby.num });   // (by its number)
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.video.game, { id: obby.id, name: 'Tower <Obby>', by: 'bob', plays: 41, thumb: '/thumb/' + obby.id });
  const seen = s.call(bob, 'video.get', { id: v.id });
  assert.equal(seen.video.game.id, obby.id);
  assert.equal(s.call(null, 'video.get', { id: v.id }).video.game.id, obby.id, 'guests too');
  assert.equal(s.call(bob, 'video.list', {}).videos[0].game, undefined, 'the feed doesn\'t need it');
});

test('only public games can be linked', () => {
  const { s, ann, secret, edit } = setup();
  const model = s.addGame(ann, 'Car', { kind: 'model' });
  const waiting = s.addGame(ann, 'New', { review: 'pending' });
  for (const bad of [secret.id, model.id, waiting.id, 'nope', '<b>', '#/game/99999'])
    assert.match(edit({ game: bad }).error, /public game/, bad);
  assert.match(s.call(ann, 'video.start', { title: 'x', size: 100, game: secret.id }).error, /public game/, 'on upload too');
});

test('an edit without the game keeps it, and an empty box takes it off', () => {
  const { obby, edit } = setup();
  edit({ game: obby.id });
  assert.equal(edit({ title: 'New name' }).video.game.id, obby.id);
  assert.equal(edit({ game: '' }).video.game, undefined);
});

test('when the game stops being public, the button goes away (and comes back)', () => {
  const { s, bob, obby, edit, v } = setup();
  edit({ game: obby.id });
  obby.access = 'friends';
  assert.equal(s.call(bob, 'video.get', { id: v.id }).video.game, undefined);
  obby.access = 'public';
  assert.equal(s.call(bob, 'video.get', { id: v.id }).video.game.id, obby.id);
  s.assets.delete(obby.id);
  assert.equal(s.call(bob, 'video.get', { id: v.id }).video.game, undefined, 'deleted games too');
});

test('the /videos/<id> page and the /embed/<id> player have the Play button', async () => {
  const { obby, edit, v, ask } = setup();
  const before = await build(ask, '/embed/' + v.id);
  assert.ok(!before.html.includes('gb-play"'), 'no game, no button');
  edit({ game: obby.id });
  const page = await build(ask, '/videos/' + v.id);
  assert.match(page.html, new RegExp('href="/app/#/game/' + obby.id + '">▶ Play this game</a>'));
  assert.ok(page.html.includes('Tower &lt;Obby&gt;') && !page.html.includes('Tower <Obby>'), 'names are escaped');
  const embed = await build(ask, '/embed/' + v.id);
  assert.match(embed.html, new RegExp('<a class="gb-play" href="https://gutsandbolts.net/app/#/game/' + obby.id + '" target="_blank" rel="noopener"'));
  assert.match(embed.html, /<body class="has-game">/);
});

test('the watch page and the upload form have it', () => {
  const page = read('website/app/videos.js');
  assert.match(page, /Play this game/);
  assert.match(page, /name="game"/);
  assert.match(read('website/app/videos.css'), /\.video-game /);
});
