// Group channels (group-channels.js): Discord-style chat pages inside a group.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { channelName, mentionsIn, kChanPage } from '../group-channels.js';

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann'), bob = s.signUp('bob'), cat = s.signUp('cat');
  s.add(ann, 500, 'test', 'test:ann');
  const g = s.call(ann, 'groups.create', { name: 'Builders', description: 'We build' }).group;
  assert.ok(s.call(bob, 'groups.join', { id: g.id }).ok);
  return { s, ann, bob, cat, g };
}

test('channel names are tidied like Discord, and @mentions are found', () => {
  assert.equal(channelName('  Game Night!! '), 'game-night');
  assert.equal(channelName('build_tips--2'), 'build_tips-2');
  assert.deepEqual(mentionsIn('hi @Ann and @bob, mail a@b.com'), ['ann', 'bob']);
});

test('every group starts with #general and #announcements; only members see them', () => {
  const { s, bob, cat, g } = setup();
  const r = s.call(bob, 'groups.channels', { id: g.id });
  assert.ok(r.ok, r.error);
  assert.deepEqual(r.channels.map((c) => c.name), ['general', 'announcements']);
  assert.equal(r.canManage, false);
  assert.match(s.call(cat, 'groups.channels', { id: g.id }).error, /Join/);
  assert.match(s.call(cat, 'groups.channelSend', { id: g.id, channel: 'general', text: 'hi' }).error, /Join/);
});

test('talking, unread counts, replies, edits, reactions and deletes', () => {
  const { s, ann, bob, g } = setup();
  let r = s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'Hello builders' });
  assert.ok(r.ok, r.error);
  const first = r.messages[0].id;
  s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'Second' });
  assert.equal(s.call(bob, 'groups.channels', { id: g.id }).channels[0].unread, 2, 'bob has two to read');
  assert.equal(s.call(bob, 'groups.get', { id: g.id }).channelUnread, 2, 'the tab shows it too');
  assert.equal(s.call(bob, 'groups.mine', {}).groups[0].unread, 2);
  assert.equal(s.call(ann, 'groups.channels', { id: g.id }).channels[0].unread, 0, 'your own messages are read');
  r = s.call(bob, 'groups.channelRead', { id: g.id, channel: 'general' });
  assert.deepEqual(r.messages.map((m) => m.text), ['Hello builders', 'Second']);
  assert.equal(r.people[ann.id].role, 'Owner');
  assert.equal(r.canTalk, true);
  assert.equal(s.call(bob, 'groups.channels', { id: g.id }).channels[0].unread, 0, 'reading marks it read');

  r = s.call(bob, 'groups.channelSend', { id: g.id, channel: 'general', text: 'hey @ann', reply: first });
  assert.equal(r.messages[0].reply.name, 'ann');
  assert.ok(ann.notes.some((n) => /mentioned you in #general/.test(n.text)), '@ann rings ann');
  const mine = r.messages[0].id;
  assert.match(s.call(ann, 'groups.channelEditMessage', { id: g.id, channel: 'general', message: mine, text: 'x' }).error, /own/);
  r = s.call(bob, 'groups.channelEditMessage', { id: g.id, channel: 'general', message: mine, text: 'hey everyone' });
  assert.ok(r.message.edited);
  r = s.call(ann, 'groups.channelReact', { id: g.id, channel: 'general', message: mine, emoji: '👍' });
  assert.deepEqual(r.message.reacts['👍'], [ann.id]);
  assert.match(s.call(bob, 'groups.channelDeleteMessage', { id: g.id, channel: 'general', message: first }).error, /own/);
  assert.ok(s.call(ann, 'groups.channelDeleteMessage', { id: g.id, channel: 'general', message: mine }).ok, 'admins delete anyone\'s');
  assert.equal(s.call(bob, 'groups.channelRead', { id: g.id, channel: 'general' }).messages.length, 2);
});

test('announcement channels: only ranks that can Shout post', () => {
  const { s, ann, bob, g } = setup();
  const r = s.call(bob, 'groups.channelSend', { id: g.id, channel: 'announcements', text: 'hi' });
  assert.match(r.error, /Shout/);
  assert.equal(s.call(bob, 'groups.channelRead', { id: g.id, channel: 'announcements' }).canTalk, false);
  assert.ok(s.call(ann, 'groups.channelSend', { id: g.id, channel: 'announcements', text: 'Big news' }).ok);
});

test('managing channels: make, rename, lock to a rank, reorder, delete', () => {
  const { s, ann, bob, g } = setup();
  assert.match(s.call(bob, 'groups.channelSave', { id: g.id, name: 'mine' }).error, /rank/);
  let r = s.call(ann, 'groups.channelSave', { id: g.id, name: 'Admin Room', topic: 'Staff only', category: 'Staff', see: 200, talk: 200 });
  assert.ok(r.ok, r.error);
  const room = r.channel;
  assert.equal(room.name, 'admin-room');
  assert.ok(!s.call(bob, 'groups.channels', { id: g.id }).channels.some((c) => c.id === room.id), 'members can\'t see it');
  assert.match(s.call(bob, 'groups.channelRead', { id: g.id, channel: room.id }).error, /gone/);
  assert.match(s.call(ann, 'groups.channelSave', { id: g.id, name: 'general' }).error, /already/);

  // An Admin can now manage channels too (the default Admin rank has "channels").
  assert.ok(s.call(ann, 'groups.member', { id: g.id, user: bob.id, action: 'rank', rank: 'Admin' }).ok);
  assert.ok(s.call(bob, 'groups.channels', { id: g.id }).canManage);
  assert.ok(s.call(bob, 'groups.channels', { id: g.id }).channels.some((c) => c.id === room.id), 'Admins see it now');
  assert.match(s.call(bob, 'groups.channelSave', { id: g.id, name: 'top', see: 255 }).error, /above your own rank/);

  r = s.call(bob, 'groups.channelSave', { id: g.id, channel: room.id, name: 'mods', slow: 30 });
  assert.equal(r.channel.name, 'mods');
  assert.equal(r.channel.slow, 30);
  r = s.call(ann, 'groups.channelOrder', { id: g.id, order: [room.id, 'general'] });
  assert.deepEqual(r.channels.map((c) => c.name), ['mods', 'general', 'announcements']);
  s.call(ann, 'groups.channelSend', { id: g.id, channel: room.id, text: 'secret' });
  r = s.call(ann, 'groups.channelRemove', { id: g.id, channel: room.id });
  assert.deepEqual(r.channels.map((c) => c.name), ['general', 'announcements']);
});

test('mutes, slow mode, blocks, and new members start with nothing unread', () => {
  const { s, ann, bob, cat, g } = setup();
  assert.match(s.call(bob, 'groups.channelMute', { id: g.id, user: ann.id, minutes: 5 }).error, /rank/);
  assert.ok(s.call(ann, 'groups.channelMute', { id: g.id, user: bob.id, minutes: 10 }).ok);
  assert.match(s.call(bob, 'groups.channelSend', { id: g.id, channel: 'general', text: 'hi' }).error, /muted/);
  assert.ok(s.call(ann, 'groups.channelMute', { id: g.id, user: bob.id, minutes: 0 }).ok);
  assert.ok(s.call(bob, 'groups.channelSend', { id: g.id, channel: 'general', text: 'free' }).ok);

  s.call(ann, 'groups.channelSave', { id: g.id, channel: 'general', name: 'general', slow: 60 });
  assert.match(s.call(bob, 'groups.channelSend', { id: g.id, channel: 'general', text: 'again' }).error, /Slow mode/);

  for (let i = 0; i < kChanPage + 5; i++) s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'msg ' + i });
  assert.ok(s.call(cat, 'groups.join', { id: g.id }).ok);
  assert.equal(s.call(cat, 'groups.channels', { id: g.id }).channels[0].unread, 0, 'joining marks what\'s there as read');
  let r = s.call(cat, 'groups.channelRead', { id: g.id, channel: 'general' });
  assert.equal(r.messages.length, kChanPage);
  assert.ok(r.more, 'older messages load on request');
  const older = s.call(cat, 'groups.channelRead', { id: g.id, channel: 'general', before: r.messages[0].id });
  assert.ok(older.messages.length > 0 && older.messages[older.messages.length - 1].id < r.messages[0].id);

  cat.blocked = [ann.id];
  if (typeof s.blocks === 'function' && s.blocks(cat, ann)) {
    r = s.call(cat, 'groups.channelRead', { id: g.id, channel: 'general' });
    assert.ok(!r.messages.some((m) => m.by === ann.id), 'no messages from people you blocked');
  }
});

test('deleting the group drops its channel messages', () => {
  const { s, ann, g } = setup();
  s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'bye' });
  assert.ok(s.call(ann, 'groups.delete', { id: g.id }).ok);
  assert.equal([...s.sql.exec('SELECT COUNT(*) AS n FROM groupchat WHERE grp = ?', g.id)][0].n, 0);
});

test('deleted messages stop counting as unread, and replies to blocked people hide their words', () => {
  const { s, ann, bob, cat, g } = setup();
  assert.ok(s.call(cat, 'groups.join', { id: g.id }).ok);
  const a = s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'oops wrong channel' }).messages[0].id;
  s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'hello' });
  assert.equal(s.call(bob, 'groups.channels', { id: g.id }).channels[0].unread, 2);
  assert.ok(s.call(ann, 'groups.channelDeleteMessage', { id: g.id, channel: 'general', message: a }).ok);
  assert.equal(s.call(bob, 'groups.channels', { id: g.id }).channels[0].unread, 1, 'the deleted one is gone from the count');
  assert.equal(s.call(bob, 'groups.get', { id: g.id }).channelUnread, 1);

  const secret = s.call(cat, 'groups.channelSend', { id: g.id, channel: 'general', text: 'secret words' }).messages[0].id;
  assert.ok(s.call(bob, 'block.add', { user: cat.id }).ok);
  assert.ok(s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'nice', reply: secret }).ok);
  const r = s.call(bob, 'groups.channelRead', { id: g.id, channel: 'general' });
  const rep = r.messages.find((m) => m.text === 'nice');
  assert.ok(rep.reply.hidden, 'the reply is marked hidden');
  assert.ok(!JSON.stringify(r).includes('secret words'), 'the blocked person\'s words never reach bob');
  assert.equal(rep.reply.name, '');
  const seen = s.call(ann, 'groups.channelRead', { id: g.id, channel: 'general' }).messages.find((m) => m.text === 'nice');
  assert.equal(seen.reply.text, 'secret words', 'people who did not block still see it');
});

test('a page full of blocked people\'s messages never stalls loading older ones', () => {
  const { s, ann, bob, cat, g } = setup();
  assert.ok(s.call(cat, 'groups.join', { id: g.id }).ok);
  for (let i = 0; i < 3; i++) s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'old ' + i });
  for (let i = 0; i < kChanPage + 10; i++) s.call(cat, 'groups.channelSend', { id: g.id, channel: 'general', text: 'spam ' + i });
  assert.ok(s.call(bob, 'block.add', { user: cat.id }).ok);
  const r = s.call(bob, 'groups.channelRead', { id: g.id, channel: 'general' });
  assert.deepEqual(r.messages.map((m) => m.text), ['old 0', 'old 1', 'old 2'], 'the older visible messages come through');
  assert.equal(r.more, false);
  assert.equal(s.call(bob, 'groups.channels', { id: g.id }).channels[0].unread, 0);
});

test('unread still counts older messages behind a long run of blocked people\'s messages', () => {
  const { s, ann, bob, cat, g } = setup();
  assert.ok(s.call(cat, 'groups.join', { id: g.id }).ok);
  assert.ok(s.call(bob, 'block.add', { user: cat.id }).ok);
  s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'for bob' });
  for (let i = 0; i < 320; i++) s.call(cat, 'groups.channelSend', { id: g.id, channel: 'general', text: 'spam ' + i });
  assert.equal(s.call(bob, 'groups.channels', { id: g.id }).channels[0].unread, 1);
});

test('deleting the newest message never lets the next one reuse its number (even after a restart)', () => {
  const { s, ann, bob, g } = setup();
  s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'one' });
  const two = s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'two' }).messages[0].id;
  s.call(bob, 'groups.channelRead', { id: g.id, channel: 'general' });
  assert.ok(s.call(ann, 'groups.channelDeleteMessage', { id: g.id, channel: 'general', message: two }).ok);
  s.chanLast.clear();   // what a restart forgets
  const three = s.call(ann, 'groups.channelSend', { id: g.id, channel: 'general', text: 'three' }).messages[0].id;
  assert.ok(three > two, 'a new number');
  assert.equal(s.call(bob, 'groups.channels', { id: g.id }).channels[0].unread, 1, 'and bob sees it as unread');
});
