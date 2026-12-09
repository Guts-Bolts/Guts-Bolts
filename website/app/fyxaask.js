// Fyxa's "Allow" cards on the website (#/fyxa). Website Fyxa mostly looks things up (fyxaweb.js),
// but for a short, fixed list of jobs it can ASK to do something for you:
//   buy an item (Catalog or Library), send a friend request, join a group.
//
// How asking works: the AI calls one of ASK_TOOLS. That does NOT do the job. It looks up the real
// thing (the real name and the real price from the server, never what the AI said), and shows an
// Allow card in the chat. Only when the person presses Allow does the page make the request, with
// the exact details shown on the card. A buy also sends the price that was on the card, so the
// server refuses it if the price changed since (worker/server.js and src/server/Server.cpp).
//
// The rules are hard-coded and nobody can turn them off: there is no bypass mode on the website,
// every card asks again (a yes is never remembered), a card works once, and cards are only kept
// in the open page (reloading the page throws waiting cards away). Trading, messages, publishing,
// deleting and settings are not on the list at all. worker/test/fyxa-ask.test.mjs checks this.

// The only requests an Allow card can make. Each one needs the person to press Allow first.
export const kAskFirstOps = ['buy', 'friends.add', 'groups.join'];
// The look-ups the ask tools make to fill in the card (all read-only).
export const kAskLookupOps = ['asset.info', 'friends.relation', 'groups.get', 'groups.list'];

const fn = (name, description, properties = {}, required = []) =>
  ({ type: 'function', function: { name, description, parameters: { type: 'object', properties, required } } });
const text = (description) => ({ type: 'string', description });

export const ASK_TOOLS = [
  fn('find_groups', 'Find groups to join.', { query: text('words to look for') }),
  fn('ask_buy_item', 'Ask the person to buy (or get, if free) a Catalog or Library item. Shows an Allow card; nothing is bought unless they press Allow.',
    { id: text('the item id, from a search') }, ['id']),
  fn('ask_add_friend', 'Ask the person to send a friend request. Shows an Allow card.', { user: text('their user name or user id') }, ['user']),
  fn('ask_join_group', 'Ask the person to join a group. Shows an Allow card.', { id: text('the group id, from find_groups') }, ['id']),
];
export const ASK_TOOL_NAMES = ASK_TOOLS.map((t) => t.function.name);

const short = (s, n) => { s = String(s == null ? '' : s).replace(/\s+/g, ' ').trim(); return s.length > n ? s.slice(0, n - 1) + '…' : s; };
const failText = (r) => 'Lookup failed: ' + short(r && r.error, 200);
const isId = (s) => /^[A-Za-z0-9:_-]{1,80}$/.test(String(s || ''));
const nameIs = (s) => /^[A-Za-z0-9 _.@-]{1,40}$/.test(String(s || ''));
let counter = 0;
const newId = () => 'ask-' + Date.now().toString(36) + '-' + (++counter);

// Runs one of ASK_TOOLS. Returns { text } (nothing to ask), or { text, ask } where ask is the card:
// { id, op, args, title, detail, yes }. Only look-ups (kAskLookupOps) are made here, never the job.
export async function prepareAsk(name, args, ctx) {
  args = args && typeof args === 'object' ? args : {};
  const look = (op, a) => (kAskLookupOps.includes(op) ? ctx.call(op, a) : Promise.resolve({ ok: false, error: 'Fyxa can\'t do that here.' }));
  const me = ctx.me ? ctx.me() : null;
  const card = (op, a, title, detail, yes) => ({ text: 'An Allow card is shown: "' + title + '". Nothing happens unless the person presses Allow. Tell them to press it if they want it.',
    ask: { id: newId(), op, args: a, title, detail, yes } });
  switch (name) {
    case 'find_groups': {
      const r = await look('groups.list', { query: short(args.query, 64) });
      if (!r || !r.ok) return { text: failText(r) };
      const list = (r.groups || []).slice(0, 8);
      return { text: list.length ? list.map((g) => '- ' + short(g.name, 40) + ' (id ' + g.id + ', ' + (g.members || 0) + ' members'
        + (g.open === false ? ', asks to join' : '') + ') page #/group/' + g.id + (g.description ? ': ' + short(g.description, 80) : '')).join('\n') : 'No groups found.' };
    }
    case 'ask_buy_item': {
      if (!isId(args.id)) return { text: 'That isn\'t an item id. Search for the item first.' };
      const r = await look('asset.info', { id: String(args.id) });
      if (!r || !r.ok) return { text: failText(r) };
      const a = r.asset || {};
      if (r.owned) return { text: 'They already own ' + short(a.name, 60) + '.' };
      if (a.kind === 'game') return { text: 'Games are free to play: use open_page with #/game/' + a.id + '.' };
      if (a.kind === 'devproduct' || a.kind === 'gamepass') return { text: 'That is bought inside its game. Use open_page with its game page instead.' };
      const price = Math.max(0, Math.trunc(Number(a.price) || 0));
      const bolts = me ? Math.trunc(Number(me.bolts) || 0) : 0;
      if (price > bolts) return { text: short(a.name, 60) + ' costs ' + price + ' Bolts and they have ' + bolts + '. They can get more Bolts on #/bolts.' };
      return card('buy', { id: String(a.id), price }, (price > 0 ? 'Buy ' : 'Get ') + short(a.name, 60) + '?',
        (price > 0 ? price + ' Bolts. You have ' + bolts + ' Bolts, so you\'d have ' + (bolts - price) + ' left.' : 'It\'s free.')
        + ' By ' + short(a.creatorName, 30) + '.', price > 0 ? 'Buy for ' + price + ' Bolts' : 'Get it');
    }
    case 'ask_add_friend': {
      const who = String(args.user || '').trim();
      if (!nameIs(who)) return { text: 'That isn\'t a user name or id.' };
      const r = await look('friends.relation', { user: who });
      if (!r || !r.ok) return { text: failText(r) };
      if (r.friendship === 'self') return { text: 'That\'s the person themselves.' };
      if (r.friendship === 'friends') return { text: 'They are already friends with ' + short(r.name, 30) + '.' };
      if (r.friendship === 'sent') return { text: 'A friend request to ' + short(r.name, 30) + ' is already waiting.' };
      return card('friends.add', { user: String(r.id) }, (r.friendship === 'received' ? 'Accept ' + short(r.name, 30) + '\'s friend request?' : 'Send ' + short(r.name, 30) + ' a friend request?'),
        r.friendship === 'received' ? short(r.name, 30) + ' already asked you, so you\'ll be friends right away.' : short(r.name, 30) + ' gets a note and can say yes or no.',
        r.friendship === 'received' ? 'Be friends' : 'Send request');
    }
    case 'ask_join_group': {
      if (!isId(args.id)) return { text: 'That isn\'t a group id. Use find_groups first.' };
      const r = await look('groups.get', { id: String(args.id) });
      if (!r || !r.ok) return { text: failText(r) };
      const g = r.group || {};
      if (r.myRole) return { text: 'They are already in ' + short(g.name, 40) + '.' };
      if (r.requested) return { text: 'They already asked to join ' + short(g.name, 40) + '; the owner hasn\'t answered yet.' };
      return card('groups.join', { id: String(g.id) }, 'Join the group ' + short(g.name, 40) + '?',
        g.open === false ? 'This group asks first: your request goes to its owner.' : 'You can leave any time from the group\'s page.',
        g.open === false ? 'Ask to join' : 'Join');
    }
    default:
      return null;   // not an ask tool
  }
}

// What happened, in words for the chat and for the AI's next step.
const doneText = (ask, r) => {
  if (!r || !r.ok) return 'It didn\'t work: ' + short(r && r.error, 200);
  if (ask.op === 'buy') return r.already ? 'They already had it.' : 'Done: it\'s theirs now.';
  if (ask.op === 'friends.add') return r.status === 'friends' ? 'Done: they are friends now.' : 'Done: the friend request was sent.';
  if (ask.op === 'groups.join') return r.requested ? 'Done: the request to join was sent to the owner.' : 'Done: they joined the group.';
  return 'Done.';
};

// The person pressed Allow (or No) on a card. Only an ask made by prepareAsk in this open page,
// still waiting, with an op in kAskFirstOps, can run, and only once. Returns the words to show.
export async function answerAsk(waiting, id, allowed, ctx) {
  const ask = waiting.get(id);
  if (!ask) return { text: 'This Allow card ran out. Ask Fyxa again.', state: 'gone' };
  waiting.delete(id);                                // works once, yes or no
  if (!allowed) return { text: 'The person said no, so nothing was done.', state: 'no' };
  if (!kAskFirstOps.includes(ask.op)) return { text: 'Fyxa can\'t do that.', state: 'no' };
  const r = await ctx.call(ask.op, ask.args);
  if (r && r.ok && r.me && ctx.setMe) ctx.setMe(r.me);
  return { text: doneText(ask, r), state: r && r.ok ? 'done' : 'failed' };
}
