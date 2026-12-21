// Profile rewards: things you earn on the Assembly Line (assembly-line.js) and show off on your
// profile. They can't be bought, sold, traded or gifted: the only way to get one is to reach its
// station (or for staff to put it on a station, #/line/edit).
//
//   - Showcase backgrounds: a backdrop behind your whole profile page (not just behind your
//     avatar like a decal background, backgrounds.js). Drawn by the website (website/app/cosmetics.js),
//     so the server only knows their ids and names.
//   - Avatar decorations: a frame around your avatar on your profile, also drawn by the website.
//   - Emojis: Guts&Bolts emojis you can react with on forum posts, chats and group channels, next
//     to the normal ones (REACTIONS in server.js). Only people who earned one can add it, but
//     everyone sees it. The reaction is kept under the emoji's id (like 'emo-bolt').
//
// Every month's run gives some of them at set stations (LINE_SLOTS). Which one a slot gives turns
// over every month (builtinCosmetic), so a new run has new ones to collect. Staff can put any of
// them on any station, or take a slot's one off, for this month's and next month's run.
//
// Kept with the account, u.cosmetics: {own: [ids, oldest first], background?: id, decoration?: id}.
//
// Requests:
//   cosmetics.get   {}           -> {owned: [{id, kind, name}], equipped: {background, decoration}}   your collection
// Your own account (meJson) also says `emojis`: the ids of the emojis you can react with.
//   cosmetics.equip {kind, id}   -> {equipped}   show one you own on your profile ('' takes it off)
// The profile request answers with `cosmetics` ({background?, decoration?: {id, kind, name}}) for the person shown.
// src/server/ServerCosmetics.cpp has the same rules.

export const KINDS = ['background', 'decoration'];   // the kinds you pick one of to show (emojis are all usable at once)
export const KIND_NAMES = { background: 'Showcase background', decoration: 'Avatar decoration', emoji: 'Emoji' };
// Every profile reward, in a fixed order (the monthly turnover goes down this list). Only add to
// the end of a kind's list, never take one out: people keep the ones they earned.
export const COSMETICS = [
  { id: 'bg-blueprint', kind: 'background', name: 'Blueprint Grid' },
  { id: 'bg-foundry', kind: 'background', name: 'Foundry Glow' },
  { id: 'bg-night-shift', kind: 'background', name: 'Night Shift' },
  { id: 'bg-hazard-bay', kind: 'background', name: 'Hazard Bay' },
  { id: 'bg-circuit', kind: 'background', name: 'Circuit Board' },
  { id: 'bg-chrome', kind: 'background', name: 'Brushed Chrome' },
  { id: 'bg-overclocked', kind: 'background', name: 'Overclocked Surge' },
  { id: 'bg-rust-belt', kind: 'background', name: 'Rust Belt' },
  { id: 'deco-gear-ring', kind: 'decoration', name: 'Gear Ring' },
  { id: 'deco-hazard-tape', kind: 'decoration', name: 'Hazard Tape' },
  { id: 'deco-gold-rivets', kind: 'decoration', name: 'Gold Rivets' },
  { id: 'deco-neon-tube', kind: 'decoration', name: 'Neon Tube' },
  { id: 'deco-circuit-trace', kind: 'decoration', name: 'Circuit Trace' },
  { id: 'deco-spark-burst', kind: 'decoration', name: 'Spark Burst' },
  { id: 'emo-bolt', kind: 'emoji', name: 'Bolt' },
  { id: 'emo-gear', kind: 'emoji', name: 'Gear' },
  { id: 'emo-wrench', kind: 'emoji', name: 'Wrench' },
  { id: 'emo-hex-nut', kind: 'emoji', name: 'Hex Nut' },
  { id: 'emo-spark', kind: 'emoji', name: 'Spark' },
  { id: 'emo-bot-grin', kind: 'emoji', name: 'Grinning Bot' },
  { id: 'emo-bot-wow', kind: 'emoji', name: 'Shocked Bot' },
  { id: 'emo-bot-sad', kind: 'emoji', name: 'Rusty Tear' },
  { id: 'emo-hammer', kind: 'emoji', name: 'Hammer' },
  { id: 'emo-magnet', kind: 'emoji', name: 'Magnet' },
  { id: 'emo-battery', kind: 'emoji', name: 'Full Charge' },
  { id: 'emo-oil-heart', kind: 'emoji', name: 'Oil Heart' },
];
const BY_ID = new Map(COSMETICS.map((c) => [c.id, c]));
export const cosmeticOf = (id) => (typeof id === 'string' && BY_ID.get(id)) || null;
export const cosmeticJson = (id) => { const c = cosmeticOf(id); return c ? { id: c.id, kind: c.kind, name: c.name } : null; };
const idsOf = (kind) => COSMETICS.filter((c) => c.kind === kind).map((c) => c.id);
export const EMOJI_IDS = idsOf('emoji');   // reactions only people who earned them can add

// The stations that give one in every run: {lane: {station: [kind, offset]}}. The offset keeps two
// slots of the same kind from giving the same one in a month.
export const LINE_SLOTS = {
  main: { 5: ['emoji', 0], 15: ['decoration', 0], 25: ['emoji', 6], 30: ['background', 0] },
  club: { 8: ['emoji', 3], 15: ['background', 4], 25: ['decoration', 3] },
};
const monthIndex = (run) => Number(run.slice(0, 4)) * 12 + Number(run.slice(5, 7)) - 1;
// What a slot gives in a run ('' for a station without one).
export function builtinCosmetic(run, lane, n) {
  const slot = LINE_SLOTS[lane] && LINE_SLOTS[lane][n];
  if (!slot || !/^\d{4}-\d{2}$/.test(run)) return '';
  const list = idsOf(slot[0]);
  return list.length ? list[(monthIndex(run) + slot[1]) % list.length] : '';
}

export const COSMETICS_COSTLY = { 'cosmetics.equip': [60, 180, 600] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });

export function installCosmetics(Cls) {
  const P = Cls.prototype;

  P.cosmeticsOf = function (u) {
    if (!u.cosmetics || typeof u.cosmetics !== 'object') u.cosmetics = {};
    if (!Array.isArray(u.cosmetics.own)) u.cosmetics.own = [];
    return u.cosmetics;
  };
  P.ownsCosmetic = function (u, id) { return !!(u && u.cosmetics && Array.isArray(u.cosmetics.own) && u.cosmetics.own.includes(id)); };
  // Give one (once). Returns {id, kind, name} if it's new to them, or null.
  P.giveCosmetic = function (u, id, where) {
    const c = cosmeticOf(id);
    if (!c || !u || u.userId === 0) return null;
    const cs = this.cosmeticsOf(u);
    if (cs.own.includes(c.id)) return null;
    cs.own.push(c.id);
    this.saveUser(u);
    this.notify(u, 'line', 'You got the ' + c.name + ' ' + KIND_NAMES[c.kind].toLowerCase() + (where ? ' from ' + where : '') + '! Show it off from your profile.', 'line');
    return cosmeticJson(c.id);
  };
  // What someone shows on their profile: {background?: {id, kind, name}} (only ones they still own).
  P.shownCosmetics = function (u) {
    const out = {};
    if (!u || !u.cosmetics) return out;
    for (const kind of KINDS) {
      const id = u.cosmetics[kind], c = cosmeticOf(id);
      if (c && c.kind === kind && this.ownsCosmetic(u, id)) out[kind] = cosmeticJson(id);
    }
    return out;
  };

  P.cosmeticsOp = function (name, me, args) {
    if (!me || me.userId === 0) return fail('Sign up to collect profile rewards.');
    const cs = this.cosmeticsOf(me);
    const equipped = () => this.shownCosmetics(me);
    if (name === 'cosmetics.get') return okay({ owned: cs.own.map(cosmeticJson).filter(Boolean), equipped: equipped() });
    const kind = typeof args.kind === 'string' ? args.kind : '';
    if (!KINDS.includes(kind)) return fail('Pick what to change: ' + KINDS.map((k) => KIND_NAMES[k].toLowerCase()).join(' or ') + '.');
    const id = typeof args.id === 'string' ? args.id.trim() : '';
    if (!id) { delete cs[kind]; this.saveUser(me); return okay({ equipped: equipped() }); }
    const c = cosmeticOf(id);
    if (!c || c.kind !== kind) return fail('That isn\'t a ' + KIND_NAMES[kind].toLowerCase() + '.');
    if (!cs.own.includes(id)) return fail('You haven\'t earned that one yet. Profile rewards come from the Assembly Line.');
    cs[kind] = id;
    this.saveUser(me);
    return okay({ equipped: equipped() });
  };

  // The emojis someone can react with (for the website's reaction pickers).
  P.emojisOf = function (u) { return EMOJI_IDS.filter((id) => this.ownsCosmetic(u, id)); };
  const meJson = P.meJson;
  P.meJson = function (u) { return Object.assign(meJson.call(this, u), { emojis: this.emojisOf(u) }); };

  const op = P.op;
  P.op = function (name, me, args) {
    if (name === 'cosmetics.get' || name === 'cosmetics.equip') return this.cosmeticsOp(name, me, args || {});
    const reply = op.call(this, name, me, args);
    if (name === 'profile' && reply && reply.ok === true && reply.user) {
      const u = this.users.get(reply.user.id);
      if (u) reply.cosmetics = this.shownCosmetics(u);
    }
    return reply;
  };
}
