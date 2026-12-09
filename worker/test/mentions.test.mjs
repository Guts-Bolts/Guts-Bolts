// @mentions: @name in a forum post, a game comment or a wall post rings that person
// (worker/mentions.js; src/server/ServerMentions.cpp has the same rules).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { mentionNames, kMaxMentions } from '../mentions.js';
import { mentionLinks } from '../../website/app/embeds.js';

const mentions = (u) => (u.notes || []).filter((n) => n.kind === 'mention');

test('finding the names: real mentions only, each once, at most 5', () => {
  assert.deepEqual(mentionNames('hey @Bob and @amy, also @bob again'), ['bob', 'amy']);
  assert.deepEqual(mentionNames('mail me at bob@mail.com'), [], 'an email isn\'t a mention');
  assert.deepEqual(mentionNames('@ab is too short, @thisnameiswaytoolongforus too long'), []);
  assert.deepEqual(mentionNames('(@amy) @amy! "@cat"'), ['amy', 'cat']);
  assert.equal(mentionNames('@aaa @bbb @ccc @ddd @eee @fff @ggg').length, kMaxMentions);
});

test('a forum thread and reply ring the people mentioned, and the note opens the thread', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  const r = s.call(ann, 'forum.post', { board: 'games', title: 'Team up', text: 'Anyone? @bob @ann @nobody' });
  assert.ok(r.ok, r.error);
  assert.equal(mentions(bob).length, 1);
  assert.match(mentions(bob)[0].text, /^ann mentioned you in a forum post: "Anyone\? @bob/);
  assert.equal(mentions(bob)[0].about, 'forum/t/' + r.thread.id);
  assert.equal(mentions(ann).length, 0, 'mentioning yourself rings nobody');
  // cat replies and mentions ann (the starter): ann gets the reply note, not a second mention note
  s.lastPost.clear();
  assert.ok(s.call(cat, 'forum.reply', { thread: r.thread.id, text: '@ann @bob sure!' }).ok);
  assert.equal(mentions(ann).length, 0, 'the starter already gets a reply note');
  assert.equal((ann.notes || []).filter((n) => n.kind === 'forum').length, 1);
  assert.equal(mentions(bob).length, 2);
});

test('blocked people and muted mentions aren\'t rung', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  assert.ok(s.call(bob, 'block.add', { user: ann.id }).ok);
  assert.ok(s.call(cat, 'notes.mute', { kind: 'mention', muted: true }).ok, 'mentions can be switched off');
  assert.ok(s.call(ann, 'forum.post', { board: 'games', title: 'Hi', text: '@bob @cat' }).ok);
  assert.equal(mentions(bob).length, 0, 'bob blocked ann');
  assert.equal(mentions(cat).length, 0, 'cat muted mentions');
});

test('game comments ring mentioned players who can see the game, not the creator twice', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat'), dan = s.signUp('dan');
  const g = s.addGame(bob, 'Bob World');
  const play = s.canPlay.bind(s);
  s.canPlay = (a, u) => u.id !== dan.id && play(a, u);
  assert.ok(s.call(ann, 'comments.post', { game: g.id, text: '@bob @cat @dan look at this' }).ok);
  assert.equal(mentions(bob).length, 0, 'the creator gets the comment note instead');
  assert.equal(mentions(cat).length, 1);
  assert.equal(mentions(cat)[0].about, 'game/' + g.id);
  assert.equal(mentions(dan).length, 0, 'can\'t see the game');
});

test('wall posts ring the people mentioned, and the note opens the wall', () => {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  s.levelsOf(bob).wallWho = 'everyone';
  assert.ok(s.call(ann, 'wall.post', { id: String(bob.userId), text: 'hi @bob, say hi to @cat' }).ok);
  assert.equal(mentions(bob).length, 0, 'the wall\'s owner gets the wall note');
  assert.equal(mentions(cat).length, 1);
  assert.equal(mentions(cat)[0].about, 'user/' + bob.userId);
});

test('the website turns @name into a profile link, but never an email', () => {
  assert.equal(mentionLinks('hi @bob!'), 'hi <a class="gb-mention" href="#/user/@bob">@bob</a>!');
  assert.equal(mentionLinks('bob@mail.com'), 'bob@mail.com');
  assert.equal(mentionLinks('&lt;@bob&gt;'), '&lt;<a class="gb-mention" href="#/user/@bob">@bob</a>&gt;');
});
