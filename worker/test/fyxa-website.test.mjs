// Fyxa on the website (website/app/fyxaweb.js): the chat page uses the free cloud Fyxa
// (fyxacloud.chat). Its own tools only LOOK THINGS UP; the few jobs it can ask to do (buy, friend
// request, join a group) are Allow cards in fyxaask.js, checked in fyxa-ask.test.mjs. There is no
// bypass mode.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { makeServer } from './helpers.mjs';
import { FYXA_WEB_TOOLS, kReadOnlyOps, kMaxStepsPerQuestion, runTool, safePage, chatToSend, askFyxa, systemPrompt } from '../../website/app/fyxaweb.js';
import { productById } from '../../website/app/products.js';

const source = readFileSync(new URL('../../website/app/fyxaweb.js', import.meta.url), 'utf8');
const app = readFileSync(new URL('../../website/app/app.js', import.meta.url), 'utf8');
const index = readFileSync(new URL('../../website/app/index.html', import.meta.url), 'utf8');

// Every op that spends, gives, sends or changes something. None may ever be reachable from website Fyxa.
const NEVER = /buy|give|gift|trade|send|post|publish|delete|remove|set|edit|equip|wear|save|rename|redeem|bid|accept|add|join|leave|claim|password|email|admin|grant|ban/i;

test('website Fyxa only ever calls read-only requests', () => {
  for (const op of kReadOnlyOps) assert.doesNotMatch(op, NEVER, op + ' is not a look-up');
  // Every call(...) / ctx.call(...) in the file names one of the read-only ops.
  const used = [...source.matchAll(/\bcall\('([a-zA-Z.]+)'/g)].map((m) => m[1]);
  assert.ok(used.length >= 6);
  for (const op of used) assert.ok(kReadOnlyOps.includes(op), op + ' is used but not in kReadOnlyOps');
  for (const t of FYXA_WEB_TOOLS) assert.doesNotMatch(t.function.name, /buy|trade|send|publish|delete|give/);
  assert.doesNotMatch(source, /bypass\s*[:=]\s*true|fyxaBypass/i);
});

test('a tool that tries another request is refused without reaching the server', async () => {
  const asked = [];
  const ctx = { call: async (op, a) => { asked.push(op); return { ok: true, assets: [] }; }, me: () => null };
  for (const t of FYXA_WEB_TOOLS) await runTool(t.function.name, { query: 'x', page: '#/bolts', label: 'Bolts' }, ctx);
  await runTool('buy_item', { id: 'x' }, ctx);
  for (const op of asked) assert.ok(kReadOnlyOps.includes(op), op);
  assert.match((await runTool('buy_item', {}, ctx)).text, /no tool/);
});

test('open_page only makes buttons to pages on this site', async () => {
  assert.equal(safePage('#/game/abc123'), '#/game/abc123');
  assert.equal(safePage('#/catalog?sort=new'), '#/catalog?sort=new');
  for (const bad of ['javascript:alert(1)', 'https://evil.example', '//evil.example', '#/x"><script>', '#/../x', '', '#/a b'])
    assert.equal(safePage(bad), '', bad);
  const ctx = { call: async () => ({ ok: true }), me: () => null };
  assert.deepEqual((await runTool('open_page', { page: '#/bolts', label: 'Get Bolts' }, ctx)).link, { page: '#/bolts', label: 'Get Bolts' });
  assert.equal((await runTool('open_page', { page: 'https://evil.example', label: 'x' }, ctx)).link, undefined);
});

test('the system words say Fyxa only asks (Allow cards) and never asks for passwords', () => {
  const p = systemPrompt({ name: 'Ann' });
  assert.match(p, /Ann/);
  assert.match(p, /nothing happens unless the person presses Allow/);
  assert.match(p, /can NOT sell, trade, send messages/);
  assert.match(p, /nobody can turn that on/);
  assert.match(p, /Never ask for a password/);
});

test('only the newest messages are sent, and errors never are', () => {
  const history = [];
  for (let i = 0; i < 30; i++) history.push({ role: i % 2 ? 'assistant' : 'user', content: 'm' + i });
  history.push({ role: 'error', content: 'oops' }, { role: 'tool', name: 'search_games', content: 'x'.repeat(5000) });
  const sent = chatToSend({ name: 'Ann' }, history);
  assert.equal(sent[0].role, 'system');
  assert.ok(sent.length <= 17);
  assert.ok(!sent.some((m) => m.role === 'error'));
  assert.ok(sent.at(-1).content.length <= 1500);
  assert.notEqual(sent[1].role, 'tool');
});

test('a whole question against the real server: look-up, then answer, counted as cloud steps', async () => {
  const s = makeServer();
  const ann = s.signUp('ann');
  s.addGame(ann, 'Lava Obby');
  const replies = [
    { choices: [{ message: { content: '', tool_calls: [{ function: { name: 'search_games', arguments: '{"query":"obby"}' } }] } }], usage: { prompt_tokens: 900, completion_tokens: 20 } },
    { choices: [{ message: { content: 'Try Lava Obby!' } }], usage: { prompt_tokens: 1000, completion_tokens: 10 } },
  ];
  const asked = [];
  s.env.AI = { run: async (model, input) => { asked.push(input); return replies.shift(); } };
  const meJson = () => s.call(ann, 'hello', {}).me;
  const ctx = { me: meJson, call: async (op, a) => { const r = s.call(ann, op, a); return r.ok && r.fyxaCloud ? s.fyxaCloudAnswer(r) : r; } };
  const history = [];
  await askFyxa('Find me an obby', history, ctx);
  assert.equal(history.at(-1).role, 'assistant');
  assert.equal(history.at(-1).content, 'Try Lava Obby!');
  const tool = history.find((m) => m.role === 'tool');
  assert.match(tool.content, /Lava Obby/);
  assert.match(tool.content, /#\/game\//);
  // The look-up's answer went back to the model, and both answers count as cloud steps.
  assert.ok(asked[1].messages.some((m) => m.role === 'tool' && /Lava Obby/.test(m.content)));
  assert.equal(s.call(ann, 'fyxacloud.usage', {}).used, 2);
});

test('a question stops after a few steps, so one question can\'t eat the day', async () => {
  let n = 0;
  const ctx = { me: () => ({ name: 'Ann' }), call: async (op) => (op === 'fyxacloud.chat'
    ? (n++, { ok: true, message: { role: 'assistant', content: '', tool_calls: [{ function: { name: 'latest_updates', arguments: {} } }] } })
    : { ok: true, updates: [] }) };
  const history = [];
  await askFyxa('loop forever', history, ctx);
  assert.equal(n, kMaxStepsPerQuestion);
  assert.match(history.at(-1).content, /fewer words/);
});

test('the cloud saying no (limit reached) shows its words', async () => {
  const s = makeServer();   // no AI binding: the server says the cloud isn't set up
  const ann = s.signUp('ann');
  const ctx = { me: () => ({ name: 'ann' }), call: async (op, a) => s.call(ann, op, a) };
  const history = [];
  await askFyxa('hi', history, ctx);
  assert.equal(history.at(-1).role, 'error');
  assert.match(history.at(-1).content, /isn't set up|switched off|steps/);
});

test('the site has a Fyxa page and product', () => {
  assert.match(app, /import \{ fyxaPages \} from '\.\/fyxaweb\.js'/);
  assert.match(app, /pages\.fyxa = fyxaPages\(/);
  assert.match(index, /fyxaweb\.css/);
  const p = productById('fyxa');
  assert.equal(p.status, 'open');
  assert.equal(p.href, '#/fyxa');
  assert.ok(p.pages.includes('fyxa'));
});
