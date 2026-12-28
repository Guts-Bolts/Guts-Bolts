// Creator dashboard extras (Create > Stats): page views and favourites over time, next to the
// plays, sales and Bolts that were there already. src/server/ServerDashboard.cpp has the same rules.
//
// How it works:
//   - A game's page, a catalog item's page and a Library page each ask asset.view {id} once when
//     they open. That counts one 'views' on today's line of the asset's creator stats (a.days,
//     kept 60 days by tally() in server.js), the same place plays and sales are counted.
//   - One person (or guest) counts once per thing per day: opening the same page ten times is one
//     view. The "seen today" list is only kept in memory and starts again each day, so it costs nothing
//     to store. The creator's own visits never count.
//   - Favourites: game.favorite and item.favorite tally 'favs' (someone added it) and 'unfavs'
//     (someone took it off) on the day it happened.
//   - creator.stats sends views30, favs30, unfavs30 (30 days, oldest first) and views60.
//
// Request (guests too, nothing comes back but ok):
//   asset.view {id} -> {}

export const DASHBOARD_GUEST_OK = ['asset.view'];
export const DASHBOARD_COSTLY = { 'asset.view': [120, 360, 600] };
export const kSeenMax = 200000;   // "seen today" entries kept before starting over (about 10 MB at most)

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const utcDay = (t) => new Date(t * 1000).toISOString().slice(0, 10);
const viewable = (a) => !!a && a.kind !== 'gamepass' && a.kind !== 'devproduct';   // (passes and products have no page of their own)

// The per-day series for creator.stats (days: the 30 day keys, oldest first).
export function dashboardSeries(a, days) {
  const d = a.days || {};
  const series = (f) => days.map((k) => (d[k] && d[k][f]) || 0);
  return { views30: series('views'), favs30: series('favs'), unfavs30: series('unfavs'),
    views60: Object.values(d).reduce((n, x) => n + (x.views || 0), 0) };
}

export function installCreatorDashboard(Cls) {
  const P = Cls.prototype;
  // Count a page view of something (at most once a day per person); see the top of this file.
  P.assetViewOp = function (me, args) {
    const a = this.assets.get(String(args && args.id || '').trim().replace(/^gb:/, ''));
    if (!a || !viewable(a) || !this.canPlay(a, me)) return fail('There\'s nothing with that ID (or it\'s private).');
    if (a.creator === me.id) return okay({ counted: false });
    const day = utcDay(Math.floor(Date.now() / 1000));
    if (!this.viewsSeen || this.viewsSeen.day !== day || this.viewsSeen.set.size >= kSeenMax) this.viewsSeen = { day, set: new Set() };
    const key = me.id + ':' + a.id;
    if (this.viewsSeen.set.has(key)) return okay({ counted: false });
    this.viewsSeen.set.add(key);
    this.tally(a, 'views');
    return okay({ counted: true });
  };
}
