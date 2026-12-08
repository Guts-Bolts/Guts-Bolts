// G&B Videos playlists: put videos in a list, and play them one after another.
// videos.js installs this (its videoOp sends every video.playlist* request here).
// src/server/ServerVideoPlaylists.cpp has the same rules.
//
// How it works:
//   - Anyone signed up can make playlists (kMostPlaylists each), with up to kPlaylistVideos videos.
//   - A playlist is public (anyone can see it, on your channel too) or private (only you).
//   - Only videos everyone can watch go in (or your own, even while they wait for a staff check).
//     A video that's deleted, or goes back to waiting, just isn't shown; it isn't lost from the list.
//   - The watch page plays a playlist in order: #/watch/<video>?list=<playlist>.
//
// Requests:
//   video.playlists      {by, video}               -> {playlists}  (someone's public ones; no `by`: yours, all of them.
//                                                                  With `video`: yours say if it's in them, as `has`)
//   video.playlist       {id}                      -> {playlist}   (with its videos; guests too)
//   video.playlistMake   {title, text, open, video} -> {playlist}  (`video`: put this one in straight away)
//   video.playlistEdit   {id, title, text, open}   -> {playlist}
//   video.playlistDelete {id}                      -> {}
//   video.playlistAdd    {id, video, on}           -> {playlist}   (on: false takes it out)
//   video.playlistMove   {id, video, to}           -> {playlist}   (to: its new place, from 0)
import { clean } from './banlists.js';

export const kPlaylistTitle = 100, kPlaylistText = 1000, kMostPlaylists = 100, kPlaylistVideos = 500;

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : '');
const now = () => Math.floor(Date.now() / 1000);
const hex = (n) => Array.from(crypto.getRandomValues(new Uint8Array(n)), (b) => b.toString(16).padStart(2, '0')).join('');

export function installVideoPlaylists(Cls) {
  const P = Cls.prototype;

  P.playlistInit = function () {
    if (this.playlists) return;
    this.sql.exec('CREATE TABLE IF NOT EXISTS video_playlists (id TEXT PRIMARY KEY, data TEXT NOT NULL)');
    this.playlists = new Map();
    for (const r of this.sql.exec('SELECT id, data FROM video_playlists')) this.playlists.set(r.id, JSON.parse(r.data));
  };
  P.playlistSave = function (p) {
    p.videos = p.videos.filter((id) => this.videos.has(id));   // (deleted videos leave for good)
    this.sql.exec('INSERT OR REPLACE INTO video_playlists (id, data) VALUES (?, ?)', p.id, JSON.stringify(p));
  };
  P.playlistCanSee = function (p, me) { return !!p && (p.open || (!!me && (p.by === me.id || this.isStaff(me)))); };
  // A video can be in a playlist when everyone can watch it, or it's the playlist maker's own.
  P.playlistVideoOk = function (v, by) { return !!v && (this.videoPublic(v) || (v.by === by && v.state === 'ready')); };
  // The videos of a playlist this person may watch, in order.
  P.playlistVideos = function (p, me) {
    const out = [];
    for (const id of p.videos) {
      const v = this.videos.get(id);
      if (v && (this.videoPublic(v) || (!!me && v.by === me.id && v.state === 'ready'))) out.push(v);
    }
    return out;
  };
  P.playlistJson = function (p, me, full = false) {
    const list = this.playlistVideos(p, me);
    const first = list.find((v) => v.thumb);
    const out = { id: p.id, title: p.title, text: p.text, open: !!p.open, by: this.videoPerson(p.by), at: p.at, edited: p.edited || 0,
      count: list.length, secs: list.reduce((n, v) => n + (v.secs || 0), 0), first: list[0] ? list[0].id : '',
      poster: first ? this.videoLinks(first).poster : '', mine: !!me && p.by === me.id };
    if (full) out.videos = list.map((v) => this.videoJson(v, me));
    return out;
  };

  P.playlistOp = function (name, me, args) {
    this.videoInit();
    this.playlistInit();
    const signedUp = !!me && me.userId > 0;
    if (name === 'video.playlists') {
      let who = null;
      if (args.by !== undefined && args.by !== '' && args.by !== null) {
        who = this.findPerson(args.by);
        if (!who) return fail('There\'s nobody with that name or number.');
      } else if (signedUp) who = me;
      else return fail('Sign up to make playlists.');
      const mine = signedUp && who.id === me.id;
      const video = str(args, 'video');
      const list = [...this.playlists.values()].filter((p) => p.by === who.id && (mine || p.open))
        .sort((x, y) => (y.edited || y.at) - (x.edited || x.at));
      return okay({ playlists: list.map((p) => Object.assign(this.playlistJson(p, me), mine && video ? { has: p.videos.includes(video) } : {})) });
    }
    const p = this.playlists.get(str(args, 'id'));
    if (name === 'video.playlist') {
      if (!this.playlistCanSee(p, me)) return fail('That playlist isn\'t here (any more).');
      return okay({ playlist: this.playlistJson(p, me, true) });
    }

    if (!signedUp) return fail('Sign up to make playlists.');
    const t = now();
    const words = () => {
      const title = clean(str(args, 'title'), kPlaylistTitle);
      if (!title) return { error: 'Give your playlist a name.' };
      return { title, text: clean(str(args, 'text'), kPlaylistText, true), open: args.open !== false && args.open !== 'private' };
    };
    if (name === 'video.playlistMake') {
      const w = words();
      if (w.error) return fail(w.error);
      let n = 0;
      for (const x of this.playlists.values()) if (x.by === me.id) n++;
      if (n >= kMostPlaylists) return fail('You have ' + kMostPlaylists + ' playlists already. Delete one first.');
      const video = str(args, 'video');
      if (video && !this.playlistVideoOk(this.videos.get(video), me.id)) return fail('That video can\'t go in a playlist.');
      const made = { id: 'pl-' + hex(6), by: me.id, title: w.title, text: w.text, open: w.open, videos: video ? [video] : [], at: t, edited: 0 };
      this.playlists.set(made.id, made);
      this.playlistSave(made);
      return okay({ playlist: this.playlistJson(made, me, true) });
    }

    if (!p || !this.playlistCanSee(p, me)) return fail('That playlist isn\'t here (any more).');
    if (name === 'video.playlistDelete') {
      if (p.by !== me.id && !this.isStaff(me)) return fail('Only the person who made it (or staff) can delete it.');
      this.playlists.delete(p.id);
      this.sql.exec('DELETE FROM video_playlists WHERE id = ?', p.id);
      return okay();
    }
    if (p.by !== me.id) return fail('Only the person who made this playlist can change it.');
    if (name === 'video.playlistEdit') {
      const w = words();
      if (w.error) return fail(w.error);
      Object.assign(p, w, { edited: t });
    } else if (name === 'video.playlistAdd') {
      const video = str(args, 'video'), on = args.on !== false, had = p.videos.includes(video);
      if (on && !had) {
        if (!this.playlistVideoOk(this.videos.get(video), me.id)) return fail('That video can\'t go in a playlist.');
        if (p.videos.length >= kPlaylistVideos) return fail('A playlist can hold ' + kPlaylistVideos + ' videos. Start another one!');
        p.videos.push(video);
      }
      if (!on && had) p.videos = p.videos.filter((x) => x !== video);
      if (on !== had) p.edited = t;
    } else if (name === 'video.playlistMove') {
      // (`to` counts the videos the maker sees: hidden ones keep their places around them)
      const video = str(args, 'video'), seen = this.playlistVideos(p, me).map((v) => v.id), from = seen.indexOf(video);
      if (from < 0) return fail('That video isn\'t in this playlist.');
      const to = Math.max(0, Math.min(seen.length - 1, Math.trunc(Number(args.to) || 0)));
      if (to !== from) {
        const target = seen[to];
        p.videos = p.videos.filter((x) => x !== video);
        const at = p.videos.indexOf(target);
        p.videos.splice(to > from ? at + 1 : at, 0, video);
        p.edited = t;
      }
    } else return fail('Unknown request.');
    this.playlistSave(p);
    return okay({ playlist: this.playlistJson(p, me, true) });
  };
}
