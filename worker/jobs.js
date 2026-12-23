// The hiring board (Communities > Jobs): find builders, scripters and artists to team up with,
// or say you're free to help. src/server/ServerJobs.cpp has the same rules.
//
// The rules:
//   - a post is either 'hiring' (I need someone) or 'forhire' (I can help), for one role
//     (JOB_ROLES), with a title, a text, and how it's paid: 'bolts' (an amount of Bolts),
//     'share' (a share of what the game earns), 'free' (for fun / a team) or 'talk' (let's talk)
//   - Guts&Bolts doesn't hold or move any Bolts for a job: it's an offer between people. The
//     page says so, and never to pay with real money or give out passwords
//   - posts stay up kJobDays days, then close by themselves; the poster can close one sooner,
//     or edit it. At most kJobOpen open posts per account
//   - anyone signed up can answer a post (one answer per post, which they can change), except
//     its poster, and not when either blocked the other. Only the poster (and staff) read the
//     answers; their bell rings ('job') at most once every kJobRing seconds per post
//   - all text goes through the text filter; staff can close any post
//
// Requests:
//   job.list   {kind, role, q, page}                    -> {posts, page, pages}        anyone
//   job.get    {id}                                     -> {post, mine, canEdit, apps?} anyone (apps: poster and staff)
//   job.post   {id?, kind, role, title, text, pay, bolts} -> {post}                    signed up (id = edit your own)
//   job.close  {id}                                     -> {post}                       poster or staff
//   job.apply  {id, text}                               -> {}                           signed up
//   job.mine   {}                                       -> {posts, applied}             signed up

export const JOB_KINDS = ['hiring', 'forhire'];
export const JOB_ROLES = ['builder', 'scripter', 'modeler', 'artist', 'animator', 'sound', 'ui', 'tester', 'other'];
export const JOB_PAY = ['bolts', 'share', 'free', 'talk'];
export const kJobTitle = 80, kJobText = 2000, kJobTextMin = 20, kJobApp = 1000, kJobAppMin = 10;
export const kJobDays = 30, kJobOpen = 3, kJobApps = 200, kJobRing = 3600, kJobBoltsMax = 1000000, kJobPage = 30;
export const JOB_LOOK_ONLY = ['job.list', 'job.get'];
export const JOB_COSTLY = { 'job.post': [10, 30, 86400], 'job.apply': [20, 60, 86400] };

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);
const str = (a, k) => (a && typeof a[k] === 'string' ? a[k] : '');
const letters = (s) => [...s].length;

export function installJobs(Cls, say) {
  const P = Cls.prototype;

  P.jobsInit = function () {
    if (this.jobs) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS jobs (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.jobs = new Map();
    for (const r of this.sql.exec('SELECT id, data FROM jobs')) this.jobs.set(r.id, JSON.parse(r.data));
  };
  P.jobSave = function (j) { this.sql.exec('INSERT OR REPLACE INTO jobs (id, data) VALUES (?, ?)', j.id, JSON.stringify(j)); };
  P.jobOpen = function (j, t) { return !j.closed && j.until > t; };
  P.jobWho = function (u) {
    return u && u.userId > 0 ? { id: u.id, userId: u.userId, name: u.name, username: u.username } : { id: '', userId: 0, name: '(deleted)', username: '' };
  };
  P.jobJson = function (j, t) {
    return { id: j.id, kind: j.kind, role: j.role, title: j.title, text: j.text, pay: j.pay, bolts: j.bolts || 0, at: j.at, edited: j.edited || 0,
      until: j.until, open: this.jobOpen(j, t), closed: !!j.closed, by: this.jobWho(this.findUser(j.by)), answers: (j.apps || []).length };
  };

  P.jobOp = function (name, me, args) {
    this.jobsInit();
    const t = now();
    if (name === 'job.list') {
      const kind = JOB_KINDS.includes(str(args, 'kind')) ? str(args, 'kind') : '';
      const role = JOB_ROLES.includes(str(args, 'role')) ? str(args, 'role') : '';
      const q = str(args, 'q').trim().toLowerCase().slice(0, 60);
      const list = [...this.jobs.values()].reverse().filter((j) => {
        if (!this.jobOpen(j, t) || (kind && j.kind !== kind) || (role && j.role !== role)) return false;
        const by = this.findUser(j.by);
        if (!by || by.userId <= 0 || by.deleted || by.banned) return false;
        if (me && me.userId > 0 && me.id !== by.id && (this.blocks(me, by) || this.blocks(by, me))) return false;
        return !q || (j.title + ' ' + j.text).toLowerCase().includes(q);
      }).sort((a, b) => b.at - a.at);
      const pages = Math.max(1, Math.ceil(list.length / kJobPage));
      const page = Math.min(pages - 1, Math.max(0, Math.floor(Number(args.page) || 0)));
      return okay({ posts: list.slice(page * kJobPage, (page + 1) * kJobPage).map((j) => this.jobJson(j, t)), page, pages, total: list.length });
    }
    if (name === 'job.get') {
      const j = this.jobs.get(str(args, 'id'));
      const by = j && this.findUser(j.by);
      if (!j || !by || by.userId <= 0 || by.deleted || (by.banned && !(me && this.isStaff(me)))) return fail('That post is gone.');
      const signed = me && me.userId > 0;
      const canEdit = !!signed && (j.by === me.id || this.isStaff(me));
      const mineApp = signed ? (j.apps || []).find((x) => x.by === me.id) : null;
      const out = { post: this.jobJson(j, t), canEdit, mine: mineApp ? { text: mineApp.text, at: mineApp.at } : null,
        blocked: !!signed && me.id !== by.id && (this.blocks(me, by) || this.blocks(by, me)) };
      if (canEdit) out.apps = (j.apps || []).map((x) => ({ by: this.jobWho(this.findUser(x.by)), text: x.text, at: x.at }));
      return okay(out);
    }
    if (!me || me.userId === 0) return fail('Sign up to use the hiring board.');
    if (name === 'job.post') {
      const id = str(args, 'id');
      const old = id ? this.jobs.get(id) : null;
      if (id && (!old || (old.by !== me.id && !this.isStaff(me)))) return fail('You can only change your own posts.');
      const kind = str(args, 'kind'), role = str(args, 'role'), pay = str(args, 'pay');
      if (!JOB_KINDS.includes(kind)) return fail('Pick whether you\'re hiring or looking for work.');
      if (!JOB_ROLES.includes(role)) return fail('Pick a role.');
      if (!JOB_PAY.includes(pay)) return fail('Pick how it\'s paid.');
      const bolts = pay === 'bolts' ? Math.floor(Number(args.bolts) || 0) : 0;
      if (pay === 'bolts' && (bolts < 1 || bolts > kJobBoltsMax)) return fail('Say how many Bolts (1 to ' + kJobBoltsMax.toLocaleString('en-US') + ').');
      const title = say(str(args, 'title'), kJobTitle, false);
      const text = say(str(args, 'text'), kJobText, true);
      if (letters(title.trim()) < 3) return fail('Give your post a title.');
      if (letters(text.trim()) < kJobTextMin) return fail('Tell people a bit more (at least ' + kJobTextMin + ' letters).');
      if (!old) {
        let open = 0;
        for (const j of this.jobs.values()) if (j.by === me.id && this.jobOpen(j, t)) open++;
        if (open >= kJobOpen) return fail('You can have ' + kJobOpen + ' open posts at once. Close one first.');
      }
      const j = old || { id: Math.random().toString(16).slice(2, 10) + t.toString(16), by: me.id, at: t, until: t + kJobDays * 86400, apps: [], rang: 0 };
      Object.assign(j, { kind, role, pay, bolts, title, text });
      if (old) j.edited = t;
      this.jobs.set(j.id, j);
      this.jobSave(j);
      return okay({ post: this.jobJson(j, t) });
    }
    const j = this.jobs.get(str(args, 'id'));
    if (name === 'job.close') {
      if (!j) return fail('That post is gone.');
      if (j.by !== me.id && !this.isStaff(me)) return fail('You can only close your own posts.');
      j.closed = true;
      this.jobSave(j);
      return okay({ post: this.jobJson(j, t) });
    }
    if (name === 'job.apply') {
      const by = j && this.findUser(j.by);
      if (!j || !by || by.userId <= 0 || by.deleted) return fail('That post is gone.');
      if (!this.jobOpen(j, t)) return fail('That post is closed.');
      if (j.by === me.id) return fail('That\'s your own post.');
      if (this.blocks(me, by) || this.blocks(by, me)) return fail('You can\'t answer this post.');
      const text = say(str(args, 'text'), kJobApp, true);
      if (letters(text.trim()) < kJobAppMin) return fail('Write a little more, so they know who you are and what you can do.');
      j.apps = j.apps || [];
      const had = j.apps.find((x) => x.by === me.id);
      if (had) Object.assign(had, { text, at: t });
      else {
        if (j.apps.length >= kJobApps) return fail('This post has lots of answers already. Try sending them a message.');
        j.apps.push({ by: me.id, text, at: t });
      }
      if (t - (j.rang || 0) >= kJobRing) {
        j.rang = t;
        this.notify(by, 'job', me.name + ' answered your post "' + j.title + '".', j.id);
      }
      this.jobSave(j);
      return okay({});
    }
    if (name === 'job.mine') {
      const posts = [], applied = [];
      for (const x of [...this.jobs.values()].reverse()) {
        if (x.by === me.id) posts.push(this.jobJson(x, t));
        else if ((x.apps || []).some((a) => a.by === me.id)) applied.push(this.jobJson(x, t));
      }
      posts.sort((a, b) => b.at - a.at);
      applied.sort((a, b) => b.at - a.at);
      return okay({ posts: posts.slice(0, 100), applied: applied.slice(0, 100) });
    }
    return fail('Unknown request.');
  };
}
