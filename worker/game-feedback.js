// Player feedback for games: players send a bug report, an idea or a note to a game's creator,
// and the creator reads them in a tidy inbox (the website's #/feedback/<game>).
// src/server/ServerGameFeedback.cpp has the same rules.
//
// The rules:
//   - anyone signed up who can play the game can send, except its creator, and not when the
//     creator blocked them (or they blocked the creator)
//   - kind is 'bug', 'idea' or 'other'; the text goes through the text filter (kFeedbackMin to
//     kFeedbackText letters)
//   - one per game every kFeedbackWait seconds per account, plus the site-wide limit in COSTLY
//   - a game keeps the newest kFeedbackKept; the oldest go first
//   - only the creator (and staff) read them. The creator marks each one open or done, or deletes it
//   - the creator's bell rings ('feedback', can be muted) at most once every kFeedbackRing seconds
//     per game, so a busy game doesn't bury their bell
//
// Requests:
//   feedback.send   {game, kind, text}        -> {}                anyone who can play it
//   feedback.list   {game, show}              -> {game, items, counts: {open, done, bug, idea, other}}
//                    show: 'open' (default), 'done', 'all', 'bug', 'idea' or 'other'
//   feedback.mark   {game, id, done}          -> {item}            creator or staff
//   feedback.delete {game, id}                -> {}                creator or staff

export const FEEDBACK_KINDS = ['bug', 'idea', 'other'];
export const kFeedbackMin = 3, kFeedbackText = 1000, kFeedbackKept = 500, kFeedbackWait = 600, kFeedbackRing = 3600;
export const FEEDBACK_COSTLY = { 'feedback.send': [20, 60, 86400] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);
const str = (a, k) => (a && typeof a[k] === 'string' ? a[k] : '');

export function installGameFeedback(Cls, say) {
  const P = Cls.prototype;

  P.feedbackInit = function () {
    if (this.feedback) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS game_feedback (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.feedback = new Map();
    for (const r of this.sql.exec('SELECT id, data FROM game_feedback')) this.feedback.set(r.id, JSON.parse(r.data));
  };
  P.feedbackOf = function (gameId) {
    this.feedbackInit();
    let box = this.feedback.get(gameId);
    if (!box) { box = { items: [], rang: 0 }; this.feedback.set(gameId, box); }
    if (!Array.isArray(box.items)) box.items = [];
    return box;
  };
  P.feedbackSave = function (gameId) {
    const box = this.feedback.get(gameId);
    if (box) this.sql.exec('INSERT OR REPLACE INTO game_feedback (id, data) VALUES (?, ?)', gameId, JSON.stringify(box));
  };
  P.feedbackItemJson = function (x) {
    const u = this.users.get(x.by);
    return { id: x.id, kind: x.kind, text: x.text, at: x.at, done: !!x.done,
      by: u && u.userId > 0 ? { id: u.id, userId: u.userId, name: u.name, username: u.username } : { id: '', userId: 0, name: '(deleted)', username: '' } };
  };

  P.feedbackOp = function (name, me, args) {
    const a = this.assets.get(str(args, 'game'));   // (its number works too)
    if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
    const t = now();
    if (name === 'feedback.send') {
      if (me.userId === 0) return fail('Sign up to send feedback.');
      if (!this.canPlay(a, me)) return fail(this.noPlay(a));
      if (a.creator === me.id) return fail('This is your own game. Its feedback is in your inbox.');
      const owner = this.users.get(a.creator);
      if (owner && (this.blocks(me, owner) || this.blocks(owner, me))) return fail('You can\'t send feedback to this game.');
      const kind = FEEDBACK_KINDS.includes(str(args, 'kind')) ? str(args, 'kind') : '';
      if (!kind) return fail('Pick what it is: a bug, an idea or something else.');
      const text = say(str(args, 'text'), kFeedbackText, true);
      if ([...text].length < kFeedbackMin) return fail('Write a little more, so the creator knows what you mean.');
      const key = 'fb:' + a.id + ':' + me.id;
      if (t - (this.lastPost.get(key) || 0) < kFeedbackWait) return fail('You just sent feedback for this game. Wait a few minutes before sending more.');
      this.lastPost.set(key, t);
      const box = this.feedbackOf(a.id);
      box.items.unshift({ id: Math.random().toString(16).slice(2, 10) + t.toString(16), by: me.id, kind, text, at: t, done: false });
      if (box.items.length > kFeedbackKept) box.items.length = kFeedbackKept;
      if (owner && t - (box.rang || 0) >= kFeedbackRing) {
        box.rang = t;
        const open = box.items.filter((x) => !x.done).length;
        this.notify(owner, 'feedback', 'New player feedback for ' + a.name + ' (' + open + ' open).', a.id);
      }
      this.feedbackSave(a.id);
      return okay({});
    }
    if (a.creator !== me.id && !this.isStaff(me)) return fail('Only the game\'s creator can read its feedback.');
    const box = this.feedbackOf(a.id);
    if (name === 'feedback.list') {
      const show = ['open', 'done', 'all', ...FEEDBACK_KINDS].includes(str(args, 'show')) ? str(args, 'show') : 'open';
      const keep = (x) => show === 'all' || (show === 'open' ? !x.done : show === 'done' ? x.done : !x.done && x.kind === show);
      const counts = { open: 0, done: 0, bug: 0, idea: 0, other: 0 };
      for (const x of box.items) {
        if (x.done) counts.done++; else { counts.open++; if (counts[x.kind] !== undefined) counts[x.kind]++; }
      }
      return okay({ game: { id: a.id, name: a.name }, show, counts, items: box.items.filter(keep).slice(0, 200).map((x) => this.feedbackItemJson(x)) });
    }
    const x = box.items.find((y) => y.id === str(args, 'id'));
    if (!x) return fail('That feedback is already gone.');
    if (name === 'feedback.mark') {
      x.done = args.done !== false;
      this.feedbackSave(a.id);
      return okay({ item: this.feedbackItemJson(x) });
    }
    if (name === 'feedback.delete') {
      box.items = box.items.filter((y) => y !== x);
      this.feedbackSave(a.id);
      return okay({});
    }
    return fail('Unknown request.');
  };
}
