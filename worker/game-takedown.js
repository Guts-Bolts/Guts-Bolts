// Staff take-downs for games: staff can take a game down (with a reason) and undo it.
// src/server/Server.cpp has the same rules.
//
// A taken-down game's review is 'removed': nobody but staff can see it, find it, play it or
// join it (its creator neither), it drops out of every list, search, Discover row and the
// sitemap, and opening its page shows "[ Content Deleted ]" (GAME_DELETED), like a deleted user. Nothing is deleted:
// the game, its versions, saves, badges, passes and stats all stay, so undoing it puts the
// game back exactly as it was. Each take-down and undo goes in the staff log, and the
// creator gets a bell note with the reason.
//
// Requests (staff only, like the other admin. requests):
//   admin.takedown  {id, reason, note}   -> {asset}      reason: a key of TAKEDOWN_REASONS
//   admin.restore   {id}                 -> {asset}      undo a take-down
//   admin.takedowns {}                   -> {games}      every taken-down game, newest first

export const TAKEDOWN_REASONS = {
  misleading: 'Empty or misleading game',
  inappropriate: 'Inappropriate content',
  sexual: 'Sexual content',
  hate: 'Hate speech or discrimination',
  harassment: 'Harassment or bullying',
  extremism: 'Violent extremism',
  scam: 'Scamming or phishing',
  exploit: 'Cheating or exploiting',
  copyright: 'Copyright (a takedown notice)',
  personal: 'Sharing personal information',
  other: 'Breaks the rules',
};
export const kTakedownNote = 200;

// Games to take down the first time a new server version starts (once each, so an undo sticks):
// { id, reason, note }, for a take-down the site's owner asks for before staff can do it by hand.
export const START_TAKEDOWNS = [
  { id: 'game-820d1da08d', reason: 'other', note: '' },   // "I lied, theres no game." (the owner asked, Dec 31 2026)
];

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);
const str = (a, k) => (a && typeof a[k] === 'string' ? a[k] : '');
const SYSTEM = { id: 'system' };
// What everyone but staff gets for a taken-down game (the website shows its Content Deleted page).
export const gameDeleted = () => ({ ok: false, code: 'GAME_DELETED', error: 'GAME_DELETED: [ Content Deleted ] — This game has been deleted.' });

export function installGameTakedown(Cls, clean) {
  const P = Cls.prototype;

  // What the creator and staff see about a take-down (publicAsset adds it).
  P.takedownJson = function (a) {
    if (!a.takedown) return {};
    const t = a.takedown;
    return { takedown: { reason: t.reason, reasonText: TAKEDOWN_REASONS[t.reason] || TAKEDOWN_REASONS.other, note: t.note || '', at: t.at } };
  };

  P.takeDownGame = function (me, a, reason, note) {
    a.takedown = { at: now(), by: me.id, reason, note, review: a.review || '', reviewNote: a.reviewNote || '' };
    a.review = 'removed';
    a.reviewNote = TAKEDOWN_REASONS[reason] + (note ? ': ' + note : '');
    const wasFeatured = !!a.featured;
    delete a.featured;   // (a featured game drops off the home page)
    this.saveAsset(a);
    this.notify(this.users.get(a.creator), 'upload', 'Staff took down your game ' + a.name + ' (' + TAKEDOWN_REASONS[reason] + ').'
      + (note ? ' Staff said: "' + note + '"' : '') + ' Only staff can see it now.', a.id);
    this.staffDid(me, 'takedown', 'Took down the game "' + a.name + '" (' + TAKEDOWN_REASONS[reason] + (note ? ': "' + note + '"' : '') + ')'
      + (wasFeatured ? ' and stopped featuring it' : ''), a.creator);
  };

  P.restoreGame = function (me, a) {
    const t = a.takedown || {};
    if (t.review) { a.review = t.review; a.reviewNote = t.reviewNote || ''; } else { delete a.review; delete a.reviewNote; }
    delete a.takedown;
    this.saveAsset(a);
    this.notify(this.users.get(a.creator), 'upload', 'Staff put your game ' + a.name + ' back up. Everyone can see it again.', a.id);
    this.staffDid(me, 'restore', 'Put the game "' + a.name + '" back up (undid a take-down)', a.creator);
  };

  P.takedownOp = function (name, me, args) {
    if (name === 'admin.takedowns') {
      const games = [...this.assets.values()].filter((a) => a.kind === 'game' && a.review === 'removed' && a.takedown)
        .sort((x, y) => y.takedown.at - x.takedown.at).slice(0, 200).map((a) => {
          const by = this.users.get(a.takedown.by);
          return Object.assign(this.publicAsset(a, me), { takenDownBy: by ? { id: by.id, userId: by.userId, name: by.name } : { id: a.takedown.by, userId: 0, name: 'System' } });
        });
      return okay({ games });
    }
    const a = this.assets.get(str(args, 'id').trim());
    if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
    if (name === 'admin.takedown') {
      if (a.review === 'removed') return fail('That game is already taken down.');
      const reason = str(args, 'reason');
      if (!TAKEDOWN_REASONS[reason]) return fail('Pick a reason for taking it down.');
      if (a.builtin) return fail('Built-in example games can\'t be taken down.');
      this.takeDownGame(me, a, reason, clean(str(args, 'note'), kTakedownNote));
      return okay({ asset: this.publicAsset(a, me) });
    }
    if (name === 'admin.restore') {
      if (a.review !== 'removed') return fail('That game isn\'t taken down.');
      this.restoreGame(me, a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    return fail('Unknown request.');
  };

  // Called when the server starts: START_TAKEDOWNS, once each.
  P.takedownsAtStart = function () {
    const done = new Set(this.getMeta('startTakedowns', []));
    let changed = false;
    for (const t of START_TAKEDOWNS) {
      if (done.has(t.id)) continue;
      const a = this.assets.get(t.id);
      if (!a) continue;   // (not on this server, or not loaded: try again next start)
      done.add(t.id);
      changed = true;
      if (a.kind === 'game' && a.review !== 'removed' && !a.builtin) this.takeDownGame(SYSTEM, a, t.reason, t.note);
    }
    if (changed) this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'startTakedowns', JSON.stringify([...done]));
  };
}
