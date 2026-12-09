// Fyxa's Allow cards on the website (website/app/fyxaask.js): the AI can only ASK to buy an item,
// send a friend request or join a group. Nothing happens until the person presses Allow, every
// time, a card works once, a reload throws waiting cards away, and a buy is refused if the price
// changed after the card was shown (worker/server.js and src/server/Server.cpp).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { ASK_TOOLS, kAskFirstOps, kAskLookupOps, prepareAsk, answerAsk } from '../../website/app/fyxaask.js';
import { askFyxa, answerCard, ALL_TOOLS, kReadOnlyOps } from '../../website/app/fyxaweb.js';

const askSource = readFileSync(new URL('../../website/app/fyxaask.js', import.meta.url), 'utf8');
const cpp = readFileSync(new URL('../../src/server/Server.cpp', import.meta.url), 'utf8');

function setup() {
  const s = makeServer();
  const ann = s.signUp('ann');
  const bob = s.signUp('bob');
  const hat = s.addGame(bob, 'Red Cap', { kind: 'hat', price: 30 });
  s.add(bob, 500, 'test', 'test:bob');
  const g = s.call(bob, 'groups.create', { name: 'Builders', description: 'We build' }).group;
  const asked = [];
  const ctx = { me: () => s.call(ann, 'hello', {}).me, call: async (op, a) => { asked.push(op); return s.call(ann, op, a); }, setMe: () => {} };
  return { s, ann, bob, hat, g, ctx, asked };
}

test('the Allow list is short and fixed: no trades, messages, publishing, deleting or settings', () => {
  assert.deepEqual(kAskFirstOps, ['buy', 'friends.add', 'groups.join']);
  for (const op of kAskLookupOps) assert.doesNotMatch(op, /buy|add|join|send|post|trade|delete|edit|\.set/, op);
  for (const op of kAskFirstOps) assert.ok(!kReadOnlyOps.includes(op), op + ' must never be a look-up');
  assert.doesNotMatch(askSource, /bypass\s*[:=]\s*true|fyxaBypass|localStorage|sessionStorage/);
  const names = ALL_TOOLS.map((t) => t.function.name);
  for (const t of ASK_TOOLS) assert.ok(names.includes(t.function.name));
  assert.ok(!names.some((n) => /trade|message|publish|delete|setting|sell/.test(n)));
});

test('asking to buy only shows a card: no Bolts move until Allow, and then only the card\'s price', async () => {
  const { s, ann, hat, ctx, asked } = setup();
  const before = s.balance(ann);
  const out = await prepareAsk('ask_buy_item', { id: hat.id }, ctx);
  assert.ok(out.ask);
  assert.match(out.ask.title, /Red Cap/);
  assert.match(out.ask.detail, /30 Bolts/);
  assert.deepEqual(out.ask.args, { id: hat.id, price: 30 });
  assert.equal(s.balance(ann), before);
  for (const op of asked) assert.ok(kAskLookupOps.includes(op), op + ' was called before Allow');
  const waiting = new Map([[out.ask.id, out.ask]]);
  const r = await answerAsk(waiting, out.ask.id, true, ctx);
  assert.equal(r.state, 'done');
  assert.equal(s.balance(ann), before - 30);
  assert.ok(s.call(ann, 'asset.info', { id: hat.id }).owned);
  // A card works once.
  assert.equal((await answerAsk(waiting, out.ask.id, true, ctx)).state, 'gone');
  assert.equal(s.balance(ann), before - 30);
});

test('No thanks does nothing, and a card from before a reload is gone', async () => {
  const { s, ann, hat, ctx } = setup();
  const before = s.balance(ann);
  const out = await prepareAsk('ask_buy_item', { id: hat.id }, ctx);
  const waiting = new Map([[out.ask.id, out.ask]]);
  assert.equal((await answerAsk(waiting, out.ask.id, false, ctx)).state, 'no');
  assert.equal((await answerAsk(new Map(), 'ask-old', true, ctx)).state, 'gone');
  assert.equal(s.balance(ann), before);
  assert.ok(!s.call(ann, 'asset.info', { id: hat.id }).owned);
});

test('a price change after the card is shown stops the buy (both servers)', async () => {
  const { s, ann, hat, ctx } = setup();
  const before = s.balance(ann);
  const out = await prepareAsk('ask_buy_item', { id: hat.id }, ctx);
  s.assets.get(hat.id).price = 90;
  const r = await answerAsk(new Map([[out.ask.id, out.ask]]), out.ask.id, true, ctx);
  assert.equal(r.state, 'failed');
  assert.match(r.text, /price changed/);
  assert.equal(s.balance(ann), before);
  // Buying without a price (the normal Buy button) still works as before.
  assert.ok(s.call(ann, 'buy', { id: hat.id }).ok);
  assert.match(cpp, /The price changed: it costs/);
});

test('it won\'t ask for things that can\'t or needn\'t be bought', async () => {
  const { s, ann, bob, hat, ctx } = setup();
  const pricey = s.addGame(bob, 'Gold Crown', { kind: 'hat', price: 5000 });
  assert.match((await prepareAsk('ask_buy_item', { id: pricey.id }, ctx)).text, /#\/bolts/);
  assert.equal((await prepareAsk('ask_buy_item', { id: pricey.id }, ctx)).ask, undefined);
  const game = s.addGame(bob, 'Lava Obby');
  assert.equal((await prepareAsk('ask_buy_item', { id: game.id }, ctx)).ask, undefined);
  assert.equal((await prepareAsk('ask_buy_item', { id: 'x"><b>' }, ctx)).ask, undefined);
  s.call(ann, 'buy', { id: hat.id });
  assert.match((await prepareAsk('ask_buy_item', { id: hat.id }, ctx)).text, /already own/);
});

test('friend requests and joining groups also wait for Allow', async () => {
  const { s, ann, bob, g, ctx } = setup();
  const f = await prepareAsk('ask_add_friend', { user: 'bob' }, ctx);
  assert.match(f.ask.title, /bob/);
  assert.equal(s.call(ann, 'friends.relation', { user: 'bob' }).friendship, 'none');
  await answerAsk(new Map([[f.ask.id, f.ask]]), f.ask.id, true, ctx);
  assert.equal(s.call(ann, 'friends.relation', { user: 'bob' }).friendship, 'sent');
  assert.match((await prepareAsk('ask_add_friend', { user: 'bob' }, ctx)).text, /already waiting/);
  assert.match((await prepareAsk('ask_add_friend', { user: 'ann' }, ctx)).text, /themselves/);

  assert.match((await prepareAsk('find_groups', { query: 'build' }, ctx)).text, new RegExp(g.id));
  const j = await prepareAsk('ask_join_group', { id: g.id }, ctx);
  assert.match(j.ask.title, /Builders/);
  assert.equal(s.call(ann, 'groups.get', { id: g.id }).myRole, '');
  await answerAsk(new Map([[j.ask.id, j.ask]]), j.ask.id, true, ctx);
  assert.ok(s.call(ann, 'groups.get', { id: g.id }).myRole);
  assert.match((await prepareAsk('ask_join_group', { id: g.id }, ctx)).text, /already in/);
  void bob;
});

test('a whole chat: Fyxa asks, the question stops, and Allow writes what happened back for Fyxa', async () => {
  const { s, ann, hat, ctx } = setup();
  let steps = 0;
  const call = async (op, a) => {
    if (op === 'fyxacloud.chat') {
      steps++;
      return { ok: true, message: { role: 'assistant', content: '', tool_calls: [
        { function: { name: 'ask_buy_item', arguments: { id: hat.id } } },
        { function: { name: 'ask_join_group', arguments: { id: 'g-x' } } }] } };
    }
    return ctx.call(op, a);
  };
  const waiting = new Map();
  const history = [];
  await askFyxa('buy me the red cap', history, { me: ctx.me, call, waiting });
  assert.equal(steps, 1, 'no more cloud steps while a card waits');
  assert.equal(waiting.size, 1, 'one card at a time');
  const card = history.find((m) => m.ask);
  assert.equal(card.ask.state, 'waiting');
  assert.equal(history.at(-1).role, 'assistant');
  assert.ok(!s.call(ann, 'asset.info', { id: hat.id }).owned);
  await answerCard(history, waiting, card.ask.id, true, { call, me: ctx.me });
  assert.equal(card.ask.state, 'done');
  assert.match(card.content, /Allow card "Buy Red Cap\?": Done/);
  assert.ok(s.call(ann, 'asset.info', { id: hat.id }).owned);
  assert.equal(await answerCard(history, waiting, card.ask.id, true, { call, me: ctx.me }), null);
});
