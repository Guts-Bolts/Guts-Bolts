// Creator earnings (Create > Earnings): how many Bolts each thing you made has earned you, and
// the fee Guts&Bolts kept. src/server/ServerEarnings.cpp has the same rules.
//
// How it works:
//   - When something you made sells (catalog item, game pass, developer product, private server),
//     the buyer pays the full price. You get kCreatorSharePercent of it (rounded down) and the
//     rest is the fee. paySeller() in server.js calls recordEarning() with both numbers.
//   - Every asset keeps a lifetime total in a.earned = {bolts, fee} (never sent to anyone but its
//     creator), and the day-by-day numbers in a.days (tally(), 60 days) get a 'fee' next to 'bolts'.
//   - Passes and products add to their game too, like tally() does, so a game shows everything
//     earned in it. The totals at the top don't count them twice.
//   - Things made before this existed have no lifetime total: it starts from the last 60 days of
//     creator stats. Days from before fees were counted work the fee out from the share
//     (estimated: true), because every sale used the same split.
//   - If a game is in a group, its sales went to the group: the item says which group.
//   - Upload fees you paid (worker/server.js FEE) come from your Bolts history ('upload:<id>').
//
// Request (needs a signed-up account):
//   creator.earnings {} -> {sharePercent, days: [30 'YYYY-MM-DD'], totals: {earned, fees, gross, earned30, fees30,
//                           uploadFees, toGroups, sales}, items: [{id, num, kind, name, price, sales, earned, fees,
//                           gross, earned30, fees30, bolts30: [30], fees30Days: [30], uploadFee, group, game, estimated}]}

export const kSharePercent = 70;
const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);
const utcDay = (t) => new Date(t * 1000).toISOString().slice(0, 10);
const MONEY_KINDS_IN_GAME = ['gamepass', 'devproduct'];

// The share and the fee of one sale at this price.
export function splitSale(price) {
  const gross = Math.max(0, Math.floor(Number(price) || 0));
  const share = Math.floor(gross * kSharePercent / 100);
  return { gross, share, fee: gross - share };
}

// The fee on a day: counted since this update, else worked out from the share.
export function dayFee(d) {
  if (!d) return { fee: 0, estimated: false };
  if (typeof d.fee === 'number') return { fee: d.fee, estimated: false };
  const bolts = d.bolts || 0;
  return bolts > 0 ? { fee: Math.ceil(bolts * (100 - kSharePercent) / kSharePercent), estimated: true } : { fee: 0, estimated: false };
}

// Lifetime totals of an asset: a.earned, or (for older things) the sum of its kept days.
export function lifetimeOf(a) {
  if (a.earned && typeof a.earned.bolts === 'number') return { bolts: a.earned.bolts, fee: a.earned.fee || 0, estimated: !!a.earned.estimated };
  let bolts = 0, fee = 0, estimated = false;
  for (const d of Object.values(a.days || {})) {
    bolts += d.bolts || 0;
    const f = dayFee(d);
    fee += f.fee;
    estimated = estimated || f.estimated;
  }
  return { bolts, fee, estimated };
}

// The report for one creator. mine: the assets they made; ledger: their Bolts history
// ([amount, reason, time, ref]); days: the last 30 day keys, oldest first; groupName(a): the
// group a sale went to, or ''.
export function earningsReport(mine, ledger, days, groupName) {
  const uploadFee = new Map();
  for (const e of ledger || []) {
    const ref = String(e[3] || '');
    if (ref.startsWith('upload:') && e[0] < 0) uploadFee.set(ref.slice(7), (uploadFee.get(ref.slice(7)) || 0) - e[0]);
  }
  const ids = new Set(mine.map((a) => a.id));
  const items = [];
  for (const a of mine) {
    const life = lifetimeOf(a);
    const d = a.days || {};
    const bolts30 = days.map((k) => (d[k] && d[k].bolts) || 0);
    let estimated = life.estimated;
    const fees30Days = days.map((k) => { const f = dayFee(d[k]); estimated = estimated || f.estimated; return f.fee; });
    const up = uploadFee.get(a.id) || 0;
    const game = MONEY_KINDS_IN_GAME.includes(a.kind) ? String((a.meta || {}).game || '') : '';
    const sells = a.kind === 'game' || (a.price || 0) > 0 || (a.sales || 0) > 0 || life.bolts > 0 || up > 0;
    if (!sells) continue;
    const earned30 = bolts30.reduce((n, x) => n + x, 0), fees30 = fees30Days.reduce((n, x) => n + x, 0);
    items.push({ id: a.id, num: a.num || 0, kind: a.kind, name: a.name, price: a.price || 0, sales: a.sales || 0,
      earned: life.bolts, fees: life.fee, gross: life.bolts + life.fee, earned30, fees30, bolts30, fees30Days,
      uploadFee: up, group: groupName(a) || '', game: game && ids.has(game) ? game : '', estimated });
  }
  items.sort((x, y) => y.earned - x.earned || y.sales - x.sales || (x.name < y.name ? -1 : 1));
  // Totals: passes and products already count on their game, so leave them out here.
  const top = items.filter((x) => !x.game);
  const sum = (f, list = top) => list.reduce((n, x) => n + x[f], 0);
  const totals = { earned: sum('earned'), fees: sum('fees'), gross: sum('gross'), earned30: sum('earned30'), fees30: sum('fees30'),
    uploadFees: sum('uploadFee', items), toGroups: sum('earned', top.filter((x) => x.group)),
    sales: sum('sales', items.filter((x) => x.kind !== 'game')) };
  return { sharePercent: kSharePercent, days, totals, items };
}

export function installEarnings(Cls) {
  const P = Cls.prototype;
  // One sale of a: share went to the seller (or their group), fee was kept. Adds up on the
  // asset's lifetime total, and its game's when it's a pass or product.
  P.recordEarning = function (a, share, fee) {
    if (!a) return;
    const life = lifetimeOf(a);   // (starts older things from their kept days)
    a.earned = { bolts: life.bolts + share, fee: life.fee + fee, estimated: life.estimated || undefined };
    if (!a.earned.estimated) delete a.earned.estimated;
    this.saveAsset(a);
    if (MONEY_KINDS_IN_GAME.includes(a.kind)) {
      const g = this.assets.get((a.meta || {}).game);
      if (g && g !== a) this.recordEarning(g, share, fee);
    }
  };
  P.earningsOp = function (name, me) {
    if (me.userId === 0) return fail('Sign up to see what you\'ve earned.');
    const t0 = now(), days = [];
    for (let i = 29; i >= 0; i--) days.push(utcDay(t0 - i * 86400));
    const mine = [...this.assets.values()].filter((a) => a.creator === me.id);
    return okay(earningsReport(mine, me.ledger, days, (a) => { const g = this.groupFor(a); return g ? g.name : ''; }));
  };
}
