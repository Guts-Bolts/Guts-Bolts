// Site search: the search box at the top of every page. One request looks through
// everything people can find on Guts&Bolts at once, and the box shows the best few of each
// kind as you type (website/app/sitesearch.js draws it). src/server/ServerSiteSearch.cpp has
// the same rules.
//
// What it looks through (only things the person searching is allowed to see):
//   games    public games they can play (not waiting for a staff check, not private, friends-only
//            or testers-only unless they can play it, not above their content level)
//   items    catalog items on sale (not Exclusive, not promo-only rewards, not waiting for a check)
//   audio    public sounds that are listed in Audio (audioListed)
//   people   accounts that aren't banned or deleted, and nobody either of you blocked
//   groups   groups (same as the Groups page list)
//   videos   public videos (ready and not waiting for a check)
//   art      art that passed the staff check
//   forum    forum threads by their title, not from someone either of you blocked
//   courses  published Academy courses with at least one lesson
// Never: private or unlisted things, pictures from G&B Image, pastes, boards, inventories,
// messages or anything waiting for a staff check (even your own: those are on your own pages).
//
// How a match is scored (searchScore): the whole name = 100, the name starts with it = 70, a
// word in the name starts with it = 50, somewhere in the name = 30, only in the extra words
// (description, tags, username) = 10. Every word you type has to be there. Ties: the more
// popular thing first, then the name A-Z.
//
// Requests:
//   search.all {q, each}  -> {q, groups: [{kind, label, total, results: [{id, title, sub, href, pic}]}]}
//                            (guests too). q: 2-64 letters. each: results per kind, 1-kMostEach.
import { ratingAllowed } from './ratings.js';

export const kQueryMost = 64, kEachDefault = 4, kMostEach = 10;
export const SEARCH_LOOK_ONLY = ['search.all'];
export const SEARCH_COSTLY = { 'search.all': [240, 600, 600] };
// The kinds, in the order the box shows them.
export const SEARCH_KINDS = [
  ['games', 'Games'], ['items', 'Catalog'], ['people', 'People'], ['groups', 'Groups'], ['videos', 'Videos'],
  ['audio', 'Audio'], ['art', 'Art'], ['forum', 'Forum'], ['courses', 'Academy'],
];

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const low = (s) => String(s || '').toLowerCase();

// The words of a search, lower case, with the extra spaces taken out.
export function searchWords(q) {
  return low(q).replace(/\s+/g, ' ').trim().slice(0, kQueryMost).split(' ').filter(Boolean);
}

// How well `name` (and the `extra` words, like a description or tags) match the search.
// 0 = not a match. (ServerSiteSearch.cpp searchScore has the same.)
export function searchScore(name, extra, q) {
  const words = Array.isArray(q) ? q : searchWords(q);
  if (!words.length) return 0;
  const n = low(name), x = low(extra), whole = words.join(' ');
  for (const w of words) if (!n.includes(w) && !x.includes(w)) return 0;
  if (n === whole) return 100;
  if (n.startsWith(whole)) return 70;
  if ((' ' + n).includes(' ' + whole)) return 50;
  if (n.includes(whole)) return 30;
  if (words.every((w) => n.includes(w))) return 25;
  return 10;
}

// The best `each` out of [score, popularity, name, result] rows.
function best(rows, each) {
  rows.sort((a, b) => b[0] - a[0] || b[1] - a[1] || (a[2] < b[2] ? -1 : a[2] > b[2] ? 1 : 0));
  return rows.slice(0, each).map((r) => r[3]);
}

// isCatalogItem(kind): is it sold in the catalog? (server.js passes its own.)
export function installSiteSearch(Cls, isCatalogItem) {
  const P = Cls.prototype;

  P.siteSearchOp = function (name, me, args) {
    if (name !== 'search.all') return fail('Unknown request.');
    args = args || {};
    const raw = typeof args.q === 'string' ? args.q : '';
    const words = searchWords(raw);
    const q = words.join(' ');
    if (q.length < 2) return fail('Type at least 2 letters to search.');
    const each = Math.min(kMostEach, Math.max(1, Math.trunc(Number(args.each) || kEachDefault)));
    const found = {};
    for (const [kind] of SEARCH_KINDS) found[kind] = [];

    // Games, catalog items and sounds: all assets.
    for (const a of this.assets.values()) {
      if (!a || a.review || a.exclusive || a.promoOnly) continue;
      if (a.kind === 'game') {
        if (!this.canPlay(a, me) || !ratingAllowed(a, me)) continue;
        const s = searchScore(a.name, (a.description || '') + ' ' + (a.genres || []).join(' '), words);
        if (!s) continue;
        const c = this.users.get(a.creator);
        found.games.push([s, a.plays || 0, low(a.name), { id: a.id, title: a.name, sub: 'by ' + (c ? c.name : a.builtin ? 'Guts' : '?') + ' · ' + (a.plays || 0) + ' plays',
          href: '#/game/' + (/^[0-9]+$/.test(a.id) || !a.num ? a.id : a.num), pic: a.thumb ? '/thumb/' + encodeURIComponent(a.id) + '?v=' + a.thumb : a.icon ? '/icon/' + encodeURIComponent(a.id) : '' }]);
      } else if (isCatalogItem(a.kind)) {
        if (!this.canPlay(a, me) || !ratingAllowed(a, me)) continue;
        const s = searchScore(a.name, a.description || '', words);
        if (!s) continue;
        found.items.push([s, (a.sales || 0) + (a.favorites || 0), low(a.name), { id: a.id, title: a.name,
          sub: (a.price > 0 ? a.price + ' Bolts' : 'Free') + ' · ' + a.kind, href: '#/item/' + a.id,
          pic: a.thumb ? '/thumb/' + encodeURIComponent(a.id) + '?v=' + a.thumb : '' }]);
      } else if (a.kind === 'audio') {
        if (!this.audioListed(a)) continue;
        this.audioInit();
        const x = this.audioExtra(a);
        const s = searchScore(a.name, (x.tags || []).join(' '), words);
        if (!s) continue;
        const c = this.users.get(a.creator);
        found.audio.push([s, x.plays || 0, low(a.name), { id: a.id, title: a.name, sub: 'by ' + (c ? c.name : '?'), href: '#/track/' + a.id, pic: '' }]);
      }
    }

    // People.
    for (const u of this.users.values()) {
      if (!u || u.banned || u.deleted || !(u.userId > 0)) continue;
      if (me && me.id !== u.id && this.blocks(me, u)) continue;
      const s = String(u.userId) === q ? 100 : searchScore(u.name, u.username || '', words);
      if (!s) continue;
      found.people.push([s, this.isVerified(u) ? 1 : 0, low(u.name), { id: u.id, title: u.name,
        sub: '@' + (u.username || u.name) + (this.isVerified(u) ? ' · Verified' : ''), href: '#/user/' + u.userId, pic: '' }]);
    }

    // Groups.
    for (const g of this.groups.values()) {
      const s = searchScore(g.name, g.description || '', words);
      if (!s) continue;
      const members = Object.keys(g.members || {}).length;
      found.groups.push([s, members, low(g.name), { id: g.id, title: g.name, sub: members + (members === 1 ? ' member' : ' members'),
        href: '#/group/' + g.id, pic: '' }]);
    }

    // Videos.
    {
      this.videoInit();
      for (const v of this.videos.values()) {
        if (!this.videoPublic(v)) continue;
        const s = searchScore(v.title, (v.tags || []).join(' '), words);
        if (!s) continue;
        const by = this.users.get(v.by);
        if (by && me && this.blocks(me, by)) continue;
        found.videos.push([s, (v.likes || []).length * 10 + (v.views || 0), low(v.title), { id: v.id, title: v.title,
          sub: 'by ' + (by ? by.name : '?') + ' · ' + (v.views || 0) + ' views', href: '#/watch/' + v.id, pic: this.videoLinks(v).poster || '' }]);
      }
    }

    // Art.
    {
      this.artInit();
      for (const p of this.art.values()) {
        if (p.review) continue;
        const s = searchScore(p.title, (p.tags || []).join(' '), words);
        if (!s) continue;
        const by = this.users.get(p.by);
        if (by && me && this.blocks(me, by)) continue;
        found.art.push([s, (p.faves || []).length, low(p.title), { id: p.id, title: p.title, sub: 'by ' + (by ? by.name : '?'),
          href: '#/artpiece/' + p.id, pic: '/artpic/' + encodeURIComponent(p.id) + '/thumb' }]);
      }
    }

    // Forum threads (by their title).
    for (const th of this.forum.values()) {
      const by = this.users.get(th.by);
      if (by && me && this.blocks(me, by)) continue;
      const s = searchScore(th.title, '', words);
      if (!s) continue;
      const replies = Math.max(0, (th.posts || []).length - 1);
      found.forum.push([s, th.last || 0, low(th.title), { id: th.id, title: th.title, sub: replies + (replies === 1 ? ' reply' : ' replies'),
        href: '#/forum/t/' + th.id, pic: '' }]);
    }

    // Academy courses.
    {
      this.academyInit();
      for (const c of this.courses.values()) {
        if (!c.published || !(c.lessons || []).length) continue;
        const s = searchScore(c.title, c.summary || '', words);
        if (!s) continue;
        found.courses.push([s, c.learners || 0, low(c.title), { id: c.id, title: c.title,
          sub: (c.lessons || []).length + ' lessons' + (c.level ? ' · ' + c.level : ''), href: '#/course/' + c.id, pic: '' }]);
      }
    }

    const groups = SEARCH_KINDS.filter(([kind]) => found[kind].length).map(([kind, label]) =>
      ({ kind, label, total: found[kind].length, results: best(found[kind], each) }));
    return okay({ q, groups });
  };
}
