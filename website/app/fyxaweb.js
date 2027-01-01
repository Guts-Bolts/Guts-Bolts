// Fyxa on the website (#/fyxa): ask the G&B AI helper about games, the Catalog, the Library,
// your account, your friends and Academy courses, from a browser instead of only in Studio.
//
// How it works: the page sends the chat to the same free cloud AI that Studio's "cloud" Fyxa
// uses (fyxacloud.chat in worker/fyxa-cloud.js), so it shares the same daily steps per account
// and the same free site-wide budget. When the AI wants to look something up, this page runs the
// lookup with your own account (the same requests the site's pages make) and sends the answer back.
//
// SAFETY: every tool in this file is a lookup. kReadOnlyOps is checked by
// worker/test/fyxa-website.test.mjs, so a change here that adds a spending or account op fails CI.
// The only things Fyxa can ask to DO are in fyxaask.js (buy an item, send a friend request, join
// a group), and each of those shows an Allow card: nothing happens until the person presses Allow,
// every time. It can't trade, send messages, publish, delete or change settings, and there is no
// "bypass" mode here. For anything else, Fyxa puts a button in the chat (open_page) that takes you
// to the page where YOU press the button yourself.

export const kMaxStepsPerQuestion = 4;   // model answers per question (each one is a cloud step)
export const kKeepMessages = 16;         // older chat is dropped before sending, to keep steps cheap
export const kToolTextMost = 1500;       // a lookup's answer is cut to this many letters
export const kStoreKey = 'gbFyxaWebChat';

import { ASK_TOOLS, ASK_TOOL_NAMES, prepareAsk, answerAsk } from './fyxaask.js';

// The only server requests website Fyxa makes. All of them only read.
import { PRODUCTS, APPS } from './products.js';   // (gb_products: every G&B product, read from the list itself)

export const kReadOnlyOps = ['list', 'friends.list', 'academy.list', 'updates.list', 'fyxacloud.usage', 'fyxacloud.chat'];

const LIBRARY_KINDS = ['model', 'decal', 'audio', 'animation', 'plugin'];
const SORTS = ['popular', 'new', 'playing', 'rated', 'favorited'];

const fn = (name, description, properties = {}, required = []) =>
  ({ type: 'function', function: { name, description, parameters: { type: 'object', properties, required } } });
const text = (description) => ({ type: 'string', description });

// Kept short on purpose: every word here is sent with every step, and steps are the free budget.
export const FYXA_WEB_TOOLS = [
  fn('search_games', 'Find games to play.', { query: text('words to look for (empty = top games)'), sort: { type: 'string', enum: SORTS } }),
  fn('search_catalog', 'Find avatar items (shirts, pants, hats, faces, gear) in the Catalog.', { query: text('words to look for'), sort: { type: 'string', enum: SORTS } }),
  fn('search_library', 'Find free things for Studio in the Library: models, decals, audio, animations, plugins.',
    { query: text('words to look for'), kind: { type: 'string', enum: LIBRARY_KINDS } }),
  fn('my_account', 'The person\'s own account: name, Bolts, club, unread messages.'),
  fn('my_items', 'Avatar items the person owns.', { query: text('optional words to filter by') }),
  fn('my_friends', 'The person\'s friends: who is online and what they play.'),
  fn('find_courses', 'Find G&B Academy courses (how to make games, script, model...).', { query: text('topic words') }),
  fn('latest_updates', 'The newest Guts&Bolts updates (what changed lately).'),
  fn('gb_products', 'Every G&B product (Games, Videos, Audio, Wallpapers... and download apps), what each is for and where it is.'),
  fn('open_page', 'Show a button that opens a site page, like #/game/<id>, #/item/<id>, #/bolts or #/settings. Use it whenever the person has to do something themselves.',
    { page: text('the page, starting with #/'), label: text('button words, 2-5 words') }, ['page', 'label']),
];
// What the AI is offered: the lookups above, plus the few Allow-card tools from fyxaask.js.
export const ALL_TOOLS = [...FYXA_WEB_TOOLS, ...ASK_TOOLS];

export function systemPrompt(me) {
  const who = me && me.name ? 'You are talking to ' + me.name + '.' : '';
  return [
    'You are Fyxa, the Guts&Bolts (G&B) AI helper, on the G&B website. ' + who,
    'G&B is a free platform: play games people made, build your own in G&B Studio (a free download), dress your avatar from the Catalog, use free models/audio/decals from the Library, earn and spend Bolts (the site\'s money). It has many other products too (call gb_products for the list).',
    'Use the tools to look things up instead of guessing. Never make up games, items, numbers or prices.',
    'Three things you can ASK to do: buy an item (ask_buy_item), send a friend request (ask_add_friend), join a group (ask_join_group). They only show an Allow card; nothing happens unless the person presses Allow. Only ask when the person wants it, one thing at a time.',
    'You can NOT sell, trade, send messages, post, publish, delete, or change settings, and nobody can turn that on. When the person wants one of those, call open_page with the page where they can do it, and tell them to press the button there themselves.',
    'Building or scripting a game happens in Studio, where Fyxa can make changes; here, explain and point to Academy courses.',
    'Never ask for a password, email code or recovery key.',
    'Answer in short, plain, friendly words. Put the most useful thing first.',
  ].join('\n');
}

// "#/game/abc" style pages only: no other sites, no javascript:, no odd letters.
export function safePage(page) {
  const p = String(page || '').trim();
  return /^#\/[A-Za-z0-9/_?=&.%-]{0,200}$/.test(p) && !p.includes('..') ? p : '';
}

const short = (s, n) => { s = String(s == null ? '' : s).replace(/\s+/g, ' ').trim(); return s.length > n ? s.slice(0, n - 1) + '…' : s; };
const price = (a) => (a.price > 0 ? a.price + ' Bolts' : 'free');
const pageOf = (a) => a.kind === 'game' ? '#/game/' + (a.num || a.id) : (['model', 'decal', 'audio', 'animation', 'plugin'].includes(a.kind) ? '#/library/' : '#/item/') + a.id;
const assetLine = (a) => '- ' + short(a.name, 60) + ' (' + a.kind + ', ' + price(a) + ', by ' + short(a.creatorName, 30)
  + (a.kind === 'game' ? ', ' + (a.plays || 0) + ' plays' + (a.playing ? ', ' + a.playing + ' playing now' : '') : '')
  + ') page ' + pageOf(a) + (a.description ? ': ' + short(a.description, 90) : '');
const listText = (r, none) => (!r || !r.ok ? 'Lookup failed: ' + short(r && r.error, 200)
  : (r.assets || []).length ? (r.assets || []).map(assetLine).join('\n') : none);
const sortOf = (s) => (SORTS.includes(s) ? s : undefined);

// The products, one line each, for gb_products. Download apps say how far along they are,
// so Fyxa never offers a download that doesn't exist (Starstruck OS is still being made).
export function productsText() {
  const site = PRODUCTS.map((p) => '- ' + p.name + ' (on the website, ' + (p.status === 'open' ? 'open now' : 'coming later') + ') page ' + p.href + ': ' + short(p.blurb, 120));
  const apps = APPS.map((a) => '- ' + a.name + ' (download app, ' + a.platform + ', ' + ({ out: 'out now', test: 'early test version', dev: 'in development, NO download yet, no other details yet' }[a.stage] || a.stage)
    + ') page ' + a.href + ': ' + short(a.blurb, 120));
  return site.concat(apps).join('\n') + '\nAll products: /products';
}

// Runs one tool. ctx: { call(op, args) -> Promise<answer>, me() }. Returns { text, link? }.
// Only ops in kReadOnlyOps are ever called (call is wrapped to refuse anything else).
export async function runTool(name, args, ctx) {
  args = args && typeof args === 'object' ? args : {};
  const call = (op, a) => (kReadOnlyOps.includes(op) ? ctx.call(op, a) : Promise.resolve({ ok: false, error: 'Fyxa can\'t do that here.' }));
  const q = short(args.query, 64);
  const me = ctx.me ? ctx.me() : null;
  switch (name) {
    case 'search_games':
      return { text: listText(await call('list', { kind: 'game', query: q, sort: sortOf(args.sort) || 'popular', limit: 8 }), 'No games found.') };
    case 'search_catalog':
      return { text: listText(await call('list', { kind: 'clothing', query: q, sort: sortOf(args.sort), limit: 8 }), 'No Catalog items found.') };
    case 'search_library': {
      const kind = LIBRARY_KINDS.includes(args.kind) ? args.kind : 'model';
      return { text: listText(await call('list', { kind, query: q, sort: sortOf(args.sort) || 'popular', limit: 8 }), 'Nothing in the Library found.') };
    }
    case 'my_account':
      if (!me) return { text: 'Not signed in.' };
      return { text: 'Name ' + me.name + ', ' + (me.bolts || 0) + ' Bolts' + (me.club ? ', Boltworks Club ' + me.club : ', not in Boltworks Club')
        + (me.verified ? ', Verified' : '') + (me.canDaily ? ', daily Bolts ready to collect (#/bolts)' : '')
        + ', ' + (me.unreadMessages || 0) + ' unread messages, ' + (me.unreadNotes || 0) + ' unread notifications. Profile #/user/' + me.userId };
    case 'my_items':
      return { text: listText(await call('list', { kind: 'clothing', owned: true, query: q, limit: 30 }), 'They don\'t own any avatar items yet.') };
    case 'my_friends': {
      const r = await call('friends.list', {});
      if (!r || !r.ok) return { text: 'Lookup failed: ' + short(r && r.error, 200) };
      const list = (r.friends || []).slice(0, 30);
      return { text: list.length ? list.map((f) => '- ' + short(f.username || f.name, 30) + (f.online ? ' (online' + (f.playing && f.playing.title ? ', playing ' + short(f.playing.title, 40) : '') + ')' : ' (offline)')
        + ' profile #/user/' + f.userId).join('\n') : 'No friends yet. People can be found on #/people.' };
    }
    case 'find_courses': {
      const r = await call('academy.list', { q, sort: 'top' });
      if (!r || !r.ok) return { text: 'Lookup failed: ' + short(r && r.error, 200) };
      const list = (r.courses || []).slice(0, 6);
      return { text: list.length ? list.map((c) => '- ' + short(c.title, 70) + ' (' + (c.level || 'any level') + ') page #/course/' + c.id + ': ' + short(c.summary, 90)).join('\n')
        : 'No courses about that yet. All courses: #/academy' };
    }
    case 'latest_updates': {
      const r = await call('updates.list', { limit: 5 });
      if (!r || !r.ok) return { text: 'Lookup failed: ' + short(r && r.error, 200) };
      return { text: (r.updates || []).map((u) => '- ' + short(u.name, 50) + (u.version ? ' (' + u.version + ')' : '') + ': ' + short(u.summary, 140)).join('\n') + '\nAll updates: #/updates' };
    }
    case 'gb_products':   // no server call: products.js is the one list of products
      return { text: productsText() };
    case 'open_page': {
      const page = safePage(args.page);
      if (!page) return { text: 'That isn\'t a page on this site. Use one starting with #/.' };
      return { text: 'A button to ' + page + ' is shown to the person.', link: { page, label: short(args.label, 40) || 'Open' } };
    }
    default:
      return { text: 'There\'s no tool called ' + short(name, 40) + ' here.' };
  }
}

// The part of the chat that is sent: the system words, then the newest messages, with long
// lookups cut. (Ollama-style messages, like Studio sends.)
export function chatToSend(me, history) {
  const tail = history.filter((m) => m && m.role !== 'error').slice(-kKeepMessages);
  while (tail.length && tail[0].role === 'tool') tail.shift();   // never start with a lookup's answer
  return [{ role: 'system', content: systemPrompt(me) },
    ...tail.map((m) => (m.role === 'tool' ? { role: 'tool', name: m.name, content: short(m.content, kToolTextMost) }
      : m.tool_calls ? { role: 'assistant', content: m.content || '', tool_calls: m.tool_calls }
        : { role: m.role, content: String(m.content || '') }))];
}

// One question: ask, run any lookups, ask again, up to kMaxStepsPerQuestion answers.
// history is changed in place; onChange() is called after each step so the page can redraw.
export async function askFyxa(question, history, ctx, onChange = () => {}) {
  history.push({ role: 'user', content: question });
  onChange();
  for (let step = 0; step < kMaxStepsPerQuestion; step++) {
    const r = await ctx.call('fyxacloud.chat', { messages: chatToSend(ctx.me(), history), tools: ALL_TOOLS });
    if (!r || !r.ok) { history.push({ role: 'error', content: (r && r.error) || 'Fyxa didn\'t answer. Try again in a bit.' }); onChange(); return; }
    const msg = r.message || {};
    const calls = Array.isArray(msg.tool_calls) ? msg.tool_calls.slice(0, 4) : [];
    if (!calls.length) { history.push({ role: 'assistant', content: String(msg.content || '').trim() || '(No answer.)' }); onChange(); return; }
    history.push({ role: 'assistant', content: String(msg.content || ''), tool_calls: calls });
    let asked = false;
    for (const c of calls) {
      const f = (c && c.function) || {};
      const name = String(f.name || '');
      if (ASK_TOOL_NAMES.includes(name)) {
        const waiting = ctx.waiting || new Map();
        const out = await prepareAsk(name, f.arguments, ctx);
        if (out.ask && (asked || waiting.size)) {   // one Allow card at a time
          history.push({ role: 'tool', name, content: 'Another Allow card is still waiting. Ask for one thing at a time.' });
        } else if (out.ask) {
          asked = true;
          waiting.set(out.ask.id, out.ask);
          const { id, title, detail, yes } = out.ask;
          history.push({ role: 'tool', name, content: out.text, ask: { id, title, detail, yes, state: 'waiting' } });
        } else history.push({ role: 'tool', name, content: out.text });
        continue;
      }
      const out = await runTool(name, f.arguments, ctx);
      history.push({ role: 'tool', name, content: out.text, link: out.link });
    }
    if (asked) {   // stop here (no more cloud steps): the person answers the card
      history.push({ role: 'assistant', content: String(msg.content || '').trim() || 'Press Allow if you want that, or No thanks if you don\'t.' });
      onChange();
      return;
    }
    onChange();
  }
  history.push({ role: 'assistant', content: 'That took a lot of looking. Ask me again in fewer words, or try a more exact question.' });
  onChange();
}

const STARTERS = ['Find me a fun obby to play', 'How many Bolts do I have?', 'Which of my friends are online?',
  'Find free tree models for my game', 'How do I start making a game?', 'What changed on G&B lately?'];

// The words on a card once it was answered (or thrown away by a reload).
const kAskStates = { done: 'You pressed Allow.', failed: 'You pressed Allow, but it didn\'t work.', no: 'You said no, so nothing was done.', gone: 'This card ran out. Ask Fyxa again if you still want it.' };

// The person answered an Allow card: run it (only if it is still waiting in this open page) and
// write what happened into the card's message, so Fyxa knows on the next question.
export async function answerCard(history, waiting, id, allowed, ctx) {
  const m = history.find((x) => x && x.role === 'tool' && x.ask && x.ask.id === id);
  if (!m || m.ask.state !== 'waiting') return null;
  const out = await answerAsk(waiting, id, allowed, ctx);
  m.ask.state = out.state;
  m.ask.result = out.text;
  m.content = 'Allow card "' + m.ask.title + '": ' + out.text;
  return out;
}

export function fyxaPages(ctx) {
  const { html, show, call, signedIn, needSignIn } = ctx;
  const me = () => ctx.me();
  const waiting = new Map();   // Allow cards still waiting: kept in this open page only, never saved
  const load = () => { try { const h = JSON.parse(sessionStorage.getItem(kStoreKey) || '[]'); return Array.isArray(h) ? h : []; } catch { return []; } };
  const save = (h) => { try { sessionStorage.setItem(kStoreKey, JSON.stringify(h.slice(-60))); } catch { /* private mode: keep it in the page only */ } };

  const hero = html`<div class="portal-hero fyxa-hero"><div><span class="portal-kicker">G&amp;B AI</span><h1>Fyxa</h1>
      <p>Ask about games, the Catalog, the Library, your account or how to make something.
        Fyxa can look things up, and it can ask to buy an item, send a friend request or join a group:
        it only does that when you press Allow, every time.</p></div></div>`;

  const bubble = (m) => {
    if (m.role === 'user') return html`<div class="fyxa-msg you"><b>You</b><div class="fyxa-text">${m.content}</div></div>`;
    if (m.role === 'error') return html`<div class="fyxa-msg oops"><div class="fyxa-text">${m.content}</div></div>`;
    if (m.role === 'tool' && m.ask) {
      const live = m.ask.state === 'waiting' && waiting.has(m.ask.id);
      return html`<div class="fyxa-msg fyxa-ask${live ? ' live' : ''}" role="group" aria-label="Allow card"><b>Fyxa asks</b>
        <div class="fyxa-ask-title">${m.ask.title}</div><div class="fyxa-text small">${m.ask.detail}</div>
        ${live ? html`<div class="fyxa-ask-buttons"><button type="button" class="btn green small" data-fyxa-allow="${m.ask.id}">Allow: ${m.ask.yes}</button>
          <button type="button" class="btn small" data-fyxa-no="${m.ask.id}">No thanks</button></div>`
          : html`<div class="small muted">${kAskStates[m.ask.state] || kAskStates.gone} ${m.ask.result && m.ask.state !== 'no' ? m.ask.result : ''}</div>`}</div>`;
    }
    if (m.role === 'tool') return m.link && safePage(m.link.page) ? html`<div class="fyxa-msg fyxa-link"><a class="btn" href="${safePage(m.link.page)}">${m.link.label}</a></div>` : '';
    if (m.tool_calls) {   // (open_page only makes a button, so it isn't "looking")
      const looked = m.tool_calls.map((c) => (c.function && c.function.name) || '').filter((n) => n && n !== 'open_page' && !n.startsWith('ask_'));
      return looked.length ? html`<div class="fyxa-msg looking small muted">Looking it up: ${looked.map((n) => n.replace(/_/g, ' ')).join(', ')}…</div>` : '';
    }
    return html`<div class="fyxa-msg fyxa"><b>Fyxa</b><div class="fyxa-text">${m.content}</div></div>`;
  };
  const usageLine = (u) => (u && u.ok ? html`${Math.max(0, u.limit - u.used)} of ${u.limit} Fyxa steps left today (a question takes 1 to ${kMaxStepsPerQuestion}).
      ${u.budgetLeft <= 0 ? ' The whole site\'s free AI for today is used up; it comes back at midnight UTC.' : ''}` : '');

  const pages = {};
  pages.fyxa = async () => {
    if (!signedIn()) { show(html`${hero}${needSignIn('chat with Fyxa')}`); return; }
    const history = load();
    for (const m of history) if (m && m.ask && m.ask.state === 'waiting' && !waiting.has(m.ask.id)) m.ask.state = 'gone';   // (a reload throws cards away)
    let busy = false;
    show(html`${hero}<div class="box fyxa-box">
        <div class="fyxa-log" id="fyxaLog" aria-live="polite"></div>
        <div class="fyxa-starters" id="fyxaStarters">${STARTERS.map((s) => html`<button type="button" class="btn small" data-fyxa-start="${s}">${s}</button>`)}</div>
        <form class="fyxa-form" id="fyxaForm">
          <textarea name="q" rows="2" maxlength="1000" placeholder="Ask Fyxa something…" aria-label="Ask Fyxa"></textarea>
          <button class="btn green" type="submit">Ask</button>
        </form>
        <p class="small muted fyxa-foot"><span id="fyxaUsage"></span>
          <button type="button" class="linkish" id="fyxaNew">New chat</button></p>
        <p class="small muted">Fyxa can be wrong, so check before you buy. Building in your game happens in
          <a href="../#download">Studio</a>, where Fyxa can make changes for you.</p></div>`);
    const log = document.getElementById('fyxaLog'), form = document.getElementById('fyxaForm');
    const draw = () => {
      log.innerHTML = html`${history.map(bubble)}${busy ? html`<div class="fyxa-msg looking small muted">Fyxa is thinking…</div>` : ''}`.s;   // html`` escapes everything
      document.getElementById('fyxaStarters').hidden = history.length > 0;
      log.scrollTop = log.scrollHeight;
      save(history);
    };
    const usage = async () => { const el = document.getElementById('fyxaUsage'); if (el) { const u = usageLine(await call('fyxacloud.usage', {})); el.innerHTML = u ? u.s : ''; } };
    const ask = async (q) => {
      q = String(q || '').trim().slice(0, 1000);
      if (!q || busy) return;
      busy = true; form.q.value = ''; form.querySelector('button').disabled = true;
      try { await askFyxa(q, history, { call, me, waiting }, draw); } finally { busy = false; form.querySelector('button').disabled = false; draw(); usage(); }
    };
    form.addEventListener('submit', (e) => { e.preventDefault(); ask(form.q.value); });
    form.q.addEventListener('keydown', (e) => { if (e.key === 'Enter' && !e.shiftKey) { e.preventDefault(); ask(form.q.value); } });
    document.querySelectorAll('[data-fyxa-start]').forEach((b) => b.addEventListener('click', () => ask(b.dataset.fyxaStart)));
    document.getElementById('fyxaNew').addEventListener('click', () => { if (busy) return; history.length = 0; waiting.clear(); draw(); });
    // Allow / No thanks on a card. The page makes the request only from this click, with the card's own details.
    log.addEventListener('click', async (e) => {
      const b = e.target.closest('[data-fyxa-allow],[data-fyxa-no]');
      if (!b || busy) return;
      busy = true; draw();
      try { await answerCard(history, waiting, b.dataset.fyxaAllow || b.dataset.fyxaNo, !!b.dataset.fyxaAllow, { call, me, setMe: ctx.setMe }); }
      finally { busy = false; draw(); }
    });
    draw(); usage();
  };
  return pages;
}
