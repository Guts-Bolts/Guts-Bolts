// G&B Videos creator stats: how your videos are doing. Views and watch time for each day,
// likes, comments, and how long people stay. videos.js installs this (its videoOp sends
// video.stats and video.watched here, and calls videoTally when a video gets a view).
// src/server/ServerVideoPlaylists.cpp has the same rules.
//
// How it works:
//   - Each video keeps `daily`: {day number: [views, seconds watched]} for the last kStatDays days,
//     and `watched`: all the seconds anyone watched it, ever. (The uploader's own watching doesn't count.)
//   - The player tells the server how long it played (video.watched) when you pause, when it ends,
//     every minute or so, and when you leave. One report is at most the video's length (and kMostReport).
//   - Only the uploader sees their stats (staff can look at anyone's, with `by`).
//
// Requests:
//   video.watched {id, secs}   -> {}                                       (guests too)
//   video.stats   {days, by}   -> {totals, days, videos}                   (days: 7, 28 or 90)
export const kStatDays = 90, kMostReport = 1800;
export const STAT_RANGES = [7, 28, 90];

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const now = () => Math.floor(Date.now() / 1000);
export const statDay = (t) => Math.floor(t / 86400);

// Add views and seconds to today's numbers, and forget days older than kStatDays.
export function tallyDaily(daily, day, views, secs) {
  const out = daily && typeof daily === 'object' ? daily : {};
  const k = String(day), row = Array.isArray(out[k]) ? out[k] : [0, 0];
  out[k] = [row[0] + views, row[1] + secs];
  for (const d of Object.keys(out)) if (Number(d) <= day - kStatDays) delete out[d];
  return out;
}

export function installVideoStats(Cls) {
  const P = Cls.prototype;

  // A view (from video.get): counted for today too.
  P.videoTally = function (v, views, secs) {
    v.daily = tallyDaily(v.daily, statDay(now()), views, secs);
    if (secs) v.watched = (v.watched || 0) + secs;
  };

  P.videoStatsOp = function (name, me, args) {
    this.videoInit();
    if (name === 'video.watched') {
      const v = this.videos.get(typeof args.id === 'string' ? args.id : '');
      if (!v || !this.videoPublic(v)) return fail('That video isn\'t here (any more).');
      const most = Math.min(kMostReport, (v.secs || kMostReport) + 5);
      const secs = Math.max(0, Math.min(most, Math.round(Number(args.secs) || 0)));
      if (!secs || (me && v.by === me.id)) return okay();
      this.videoTally(v, 0, secs);
      this.videoSave(v);
      return okay();
    }
    if (name !== 'video.stats') return fail('Unknown request.');
    if (!me || me.userId === 0) return fail('Sign up to see your video stats.');
    let who = me;
    if (args.by !== undefined && args.by !== '' && args.by !== null) {
      who = this.findPerson(args.by);
      if (!who) return fail('There\'s nobody with that name or number.');
      if (who.id !== me.id && !this.isStaff(me)) return fail('You can only see your own stats.');
    }
    const range = STAT_RANGES.includes(Number(args.days)) ? Number(args.days) : 28;
    const today = statDay(now()), from = today - range + 1;
    const days = [];
    for (let d = from; d <= today; d++) days.push({ day: d, views: 0, secs: 0 });
    const totals = { videos: 0, views: 0, likes: 0, comments: 0, watched: 0, rangeViews: 0, rangeWatched: 0, followers: (who.followers || []).length };
    const videos = [];
    for (const v of this.videos.values()) {
      if (v.by !== who.id || v.state !== 'ready') continue;
      let rv = 0, rs = 0;
      for (const [d, row] of Object.entries(v.daily || {})) {
        const i = Number(d) - from;
        if (i < 0 || i >= days.length) continue;
        days[i].views += row[0]; days[i].secs += row[1];
        rv += row[0]; rs += row[1];
      }
      const views = v.views || 0, watched = v.watched || 0;
      totals.videos++; totals.views += views; totals.likes += v.likes.length; totals.comments += v.comments.length;
      totals.watched += watched; totals.rangeViews += rv; totals.rangeWatched += rs;
      videos.push(Object.assign(this.videoJson(v, me), {
        watched, rangeViews: rv, rangeWatched: rs,
        avgSecs: views ? Math.round(watched / views) : 0,   // how long people stay, on average
        avgPart: views && v.secs ? Math.round(Math.min(1, watched / views / v.secs) * 1000) / 1000 : 0,   // ...as a part of the whole video (0 to 1)
      }));
    }
    videos.sort((x, y) => y.rangeViews - x.rangeViews || y.views - x.views || y.at - x.at);
    return okay({ range, today, totals, days, videos });
  };
}
