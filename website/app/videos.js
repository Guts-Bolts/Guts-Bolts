// G&B Videos' pages (worker/videos.js does the work on the server):
//   #/videos?sort=&cat=&tag=&by=&q=&page=   the home feed (newest, trending this week, most liked)
//   #/watch/<id>                            one video: the player, likes, comments, up next
//   #/videoupload[?edit=<id>]               upload a video (or change its words)
//   #/watch/<id>?list=<playlist>            a video, playing a playlist in order (the next one starts when it ends)
//   #/playlists?by=<userId|me>              someone's playlists (yours: make new ones)
//   #/playlist/<id>                         one playlist: play all, and (yours) reorder or take videos out
//   #/videostats?days=7|28|90               your creator stats: views and watch time per day, and per video
// app.js hands over its helpers with videoPages(ctx), and adds the pages it returns.

import { gbPlayer } from './videoplayer.js';   // the YouTube-style player
import { shortsRow } from './shorts.js';   // the row of Shorts on the home feed (#/shorts)

export const VIDEO_CAT_NAMES = { gaming: 'Gaming', music: 'Music', funny: 'Funny', howto: 'How-to', animation: 'Animation',
  vlog: 'Vlogs', sports: 'Sports', science: 'Science & tech', news: 'News', other: 'Other' };
const SORTS = [['new', 'Newest'], ['week', 'Trending this week'], ['top', 'Most liked'], ['views', 'Most watched']];
const kMostBytes = 95 * 1024 * 1024, kThumbBytes = 200 * 1024;   // (worker/videos.js)

const params = () => new URLSearchParams((location.hash.split('?')[1] || ''));

// 75 -> "1:15", 3725 -> "1:02:05"
export function videoTime(secs) {
  const s = Math.max(0, Math.round(Number(secs) || 0)), h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), r = s % 60;
  return (h ? h + ':' + String(m).padStart(2, '0') : String(m)) + ':' + String(r).padStart(2, '0');
}
// 1234 -> "1.2K"
export function videoCount(n) {
  n = Number(n) || 0;
  if (n < 1000) return String(n);
  if (n < 1e6) return (n / 1000).toFixed(n < 10000 ? 1 : 0).replace(/\.0$/, '') + 'K';
  return (n / 1e6).toFixed(1).replace(/\.0$/, '') + 'M';
}

const blobB64 = (blob) => new Promise((ok, bad) => {
  const r = new FileReader();
  r.onload = () => ok(String(r.result).replace(/^data:[^,]*,/, ''));
  r.onerror = () => bad(new Error('Couldn\'t read that file.'));
  r.readAsDataURL(blob);
});
// Draw something (a video frame or a picture) at most `side` pixels wide, as a JPEG small enough to send.
async function snapshot(source, w, h) {
  for (const [side, q] of [[640, 0.82], [480, 0.75], [320, 0.7]]) {
    const k = Math.min(1, side / Math.max(w, h));
    const c = document.createElement('canvas');
    c.width = Math.max(1, Math.round(w * k)); c.height = Math.max(1, Math.round(h * k));
    const g = c.getContext('2d');
    g.fillStyle = '#000'; g.fillRect(0, 0, c.width, c.height);
    g.drawImage(source, 0, 0, c.width, c.height);
    const blob = await new Promise((ok) => c.toBlob(ok, 'image/jpeg', q));
    if (blob && blob.size <= kThumbBytes) return blob;
  }
  return null;
}
// What the browser can tell about a video file: how long, how big, and a picture from it.
function lookAtVideo(file) {
  return new Promise((ok) => {
    const url = URL.createObjectURL(file), v = document.createElement('video');
    let done = false;
    const finish = (info) => { if (done) return; done = true; ok(Object.assign({ url }, info)); };
    v.muted = true; v.playsInline = true; v.preload = 'auto';
    v.onloadedmetadata = () => { v.currentTime = Math.min(1.5, (v.duration || 0) / 3); };
    v.onseeked = async () => {
      const thumb = v.videoWidth ? await snapshot(v, v.videoWidth, v.videoHeight).catch(() => null) : null;
      finish({ secs: v.duration || 0, w: v.videoWidth, h: v.videoHeight, thumb });
    };
    v.onerror = () => finish({ secs: 0, w: 0, h: 0, thumb: null, unplayable: true });
    setTimeout(() => finish({ secs: v.duration || 0, w: v.videoWidth || 0, h: v.videoHeight || 0, thumb: null }), 8000);
    v.src = url;
  });
}
// Send the file to the upload address with a progress bar (fetch can't show upload progress).
function sendFile(address, file, onProgress) {
  return new Promise((ok) => {
    const x = new XMLHttpRequest();
    x.open('PUT', address);
    x.upload.onprogress = (e) => { if (e.lengthComputable) onProgress(e.loaded / e.total); };
    x.onload = () => { try { ok(JSON.parse(x.responseText)); } catch { ok({ ok: false, error: 'The server said something odd (' + x.status + '). Try again.' }); } };
    x.onerror = () => ok({ ok: false, error: 'The upload stopped. Check your connection and try again.' });
    x.send(file);
  });
}

// 5400 seconds -> "1.5 h", 300 -> "5 min", 40 -> "40 s"
export function watchHours(secs) {
  const s = Math.max(0, Math.round(Number(secs) || 0));
  if (s >= 3600) return (s / 3600).toFixed(s >= 36000 ? 0 : 1).replace(/\.0$/, '') + ' h';
  return s < 60 ? s + ' s' : Math.round(s / 60) + ' min';
}
export function videoPages(ctx) {
  const { html, call, pageCall, signedIn, toast, ago, needSignIn, reportLink, verified } = ctx;
  const me = () => ctx.me();
  const person = (p) => html`<a href="#/videos?by=${p.userId}">${p.name}</a>${verified(p.verified)}`;
  // The round avatar picture (headshots.js through app.js), or a plain letter where there isn't one.
  const face = (p, size) => ctx.headshot ? ctx.headshot(p, size)
    : html`<span class="video-face-letter" style="width:${size}px;height:${size}px">${String((p && p.name) || '?').slice(0, 1).toUpperCase()}</span>`;

  // Every Videos page except the watch and playlist pages has a simple menu on the left, like a
  // video site's sidebar. It stays inside the page body: the site's top bar is app.js's. While
  // the menu is on screen, the Videos links bar under the top bar steps aside (videos.css), so
  // the same links aren't shown twice; on phones the menu hides and that bar is back.
  const sideLink = (href, icon, label, on) => html`<a class="video-side-link ${on ? 'on' : ''}" href="${href}"><span class="video-side-icon" aria-hidden="true">${icon}</span><span>${label}</span></a>`;
  const sideNav = () => {
    const h = location.hash || '#/videos', q = params(), page = (h.split('?')[0] || '').replace(/^#\//, '');
    const homeOn = page === 'videos' && !q.get('by') && !q.get('sort') && !q.get('q') && !q.get('tag');
    const staff = signedIn() && me().staff;
    return html`<nav class="video-side" aria-label="Videos menu">
      ${sideLink('#/videos', '⌂', 'Home', homeOn)}
      ${sideLink('#/shorts', '⚡', 'Shorts', page === 'shorts')}
      ${sideLink('#/live', '●', 'Live', page === 'live')}
      <hr class="video-side-line">
      <span class="video-side-head">Explore</span>
      ${SORTS.filter(([k]) => k !== 'new').map(([k, label]) => sideLink('#/videos?sort=' + k, k === 'week' ? '🔥' : k === 'top' ? '👍' : '👁', label, page === 'videos' && q.get('sort') === k && !q.get('by')))}
      <hr class="video-side-line">
      <span class="video-side-head">You</span>
      ${sideLink('#/videos?by=me', '▶', 'My videos', page === 'videos' && q.get('by') === 'me')}
      ${sideLink('#/playlists?by=me', '☰', 'Playlists', page === 'playlists')}
      ${sideLink('#/videostats', '📈', 'My stats', page === 'videostats')}
      <hr class="video-side-line">
      ${sideLink('#/videoupload', '✚', 'Upload', page === 'videoupload')}
      ${sideLink('#/golive', '🔴', 'Go live', false)}
      ${staff ? sideLink('#/videos?sort=pending', '🛡', 'Waiting for a check', page === 'videos' && q.get('sort') === 'pending') : ''}
    </nav>`;
  };
  // show() with the menu. (The old big banner at the top is gone: the videos come first now.)
  const show = (body) => ctx.show(html`<div class="video-page">${sideNav()}<div class="video-body">${body}</div></div>`);
  const showBare = (body) => ctx.show(body);   // the watch and playlist pages: the video gets the room
  const hero = '';

  const flag = (v) => v.state === 'uploading' ? 'Upload didn\'t finish' : v.review === 'pending' ? 'Waiting for a check' : v.review ? 'Didn\'t pass' : '';
  // One video in a grid: a big picture with its length, then the uploader's face, the title,
  // who made it and "views · when".
  const card = (v) => html`<a class="video-card" href="#/watch/${v.id}">
      <span class="video-thumb">${v.poster ? html`<img loading="lazy" src="${v.poster}" alt="${v.title}">` : html`<span class="video-nopic">&#9654;</span>`}
        ${v.secs ? html`<span class="video-time">${videoTime(v.secs)}</span>` : ''}</span>
      <span class="video-card-meta"><span class="video-card-face">${face(v.by, 36)}</span>
      <span class="video-card-text"><b>${v.title}</b><span class="small muted">${v.by.name}${v.by.verified ? html` <span class="video-check" title="Verified">&#10004;</span>` : ''}</span>
        <span class="small muted">${videoCount(v.views)} views &middot; ${ago(v.at)}${flag(v) ? html` &middot; <span class="video-flag">${flag(v)}</span>` : ''}</span></span></span></a>`;

  const feedLink = (cur, change) => {
    const q = new URLSearchParams(cur);
    for (const [k, v] of Object.entries(change)) { if (v === '' || v === null || v === undefined) q.delete(k); else q.set(k, String(v)); }
    if (!('page' in change)) q.delete('page');
    const s = q.toString();
    return '#/videos' + (s ? '?' + s : '');
  };

  const pages = {};

  // A small bar chart, one bar a day (the newest on the right), in the site's red.
  const barChart = (days, value, label) => {
    const vals = days.map(value), top = Math.max(0, ...vals), w = 100 / Math.max(1, days.length);
    const date = (d) => new Date(d * 86400000).toLocaleDateString(undefined, { month: 'short', day: 'numeric', timeZone: 'UTC' });
    return html`<div class="video-chart"><svg viewBox="0 0 100 40" preserveAspectRatio="none" role="img" aria-label="${label(top)} on the busiest day">${vals.map((n, i) => {
      const h = n && top ? Math.max(0.6, (n / top) * 38) : 0;
      return html`<rect x="${(i * w + w * 0.12).toFixed(3)}" y="${(40 - h).toFixed(3)}" width="${(w * 0.76).toFixed(3)}" height="${h.toFixed(3)}"><title>${date(days[i].day)}: ${label(n)}</title></rect>`;
    })}</svg><div class="video-chart-axis small muted"><span>${date(days[0].day)}</span><span>busiest day: ${label(top)}</span><span>${date(days[days.length - 1].day)}</span></div></div>`;
  };

  // --- playlists (worker/video-playlists.js) ---
  const watchLink = (vid, list, auto) => '#/watch/' + encodeURIComponent(vid) + (list ? '?list=' + encodeURIComponent(list) + (auto ? '&auto=1' : '') : '');
  const listTime = (secs) => secs >= 3600 ? Math.floor(secs / 3600) + ' h ' + Math.round((secs % 3600) / 60) + ' min' : Math.max(secs ? 1 : 0, Math.round(secs / 60)) + ' min';
  const listCard = (p) => html`<a class="video-card" href="#/playlist/${p.id}">
      <span class="video-thumb">${p.poster ? html`<img loading="lazy" src="${p.poster}" alt="${p.title}">` : html`<span class="video-nopic">&#9776;</span>`}
        <span class="video-list-count">&#9776; ${p.count} video${p.count === 1 ? '' : 's'}</span></span>
      <span class="video-card-text"><b>${p.title}</b><span class="small muted">${p.by.name}${p.open ? '' : ' \u00b7 Private'}</span>
        <span class="small muted">${listTime(p.secs)}${p.edited || p.at ? html` &middot; updated ${ago(p.edited || p.at)}` : ''}</span></span></a>`;
  // The box beside the player while you play a playlist.
  const playlistPanel = (p, current) => {
    const at = p.videos.findIndex((x) => x.id === current);
    return html`<div class="video-playlist"><h2 class="boxhead"><a href="#/playlist/${p.id}">${p.title}</a></h2>
      <p class="small muted">${p.by.name} &middot; ${at >= 0 ? at + 1 : '-'} / ${p.count}</p>
      <div class="video-playlist-list">${p.videos.map((x, i) => html`<a class="${x.id === current ? 'on' : ''}" href="${watchLink(x.id, p.id)}">
        <span class="video-playlist-n">${x.id === current ? '\u25B6' : i + 1}</span>
        <span class="video-playlist-pic">${x.poster ? html`<img loading="lazy" src="${x.poster}" alt="">` : ''}</span>
        <span class="video-playlist-words"><b>${x.title}</b><span class="small muted">${x.by.name} &middot; ${videoTime(x.secs)}</span></span></a>`)}</div></div>`;
  };
  // "Save": tick the playlists this video is in, or make a new one with it.
  async function saveBox(box, v) {
    box.innerHTML = html`<p class="small muted">Loading your playlists...</p>`.s;
    const r = await call('video.playlists', { video: v.id });
    if (!r.ok) { box.innerHTML = html`<p class="error">${r.error}</p>`.s; return; }
    box.innerHTML = html`<b>Save to...</b>
      ${r.playlists.length ? html`<div class="video-save-list">${r.playlists.map((p) => html`<label><input type="checkbox" data-list="${p.id}" ${p.has ? 'checked' : ''}>
        ${p.title} <span class="small muted">(${p.count})${p.open ? '' : ' \u00b7 Private'}</span></label>`)}</div>`
        : html`<p class="small muted">You don't have any playlists yet. Make one:</p>`}
      <form class="row video-save-new" data-list-new><input type="text" name="title" maxlength="100" placeholder="New playlist name" required style="flex:1">
        <label class="small"><input type="checkbox" name="private"> Private</label> <button class="btn small green">Make</button></form>`.s;
    box.querySelectorAll('[data-list]').forEach((c) => c.addEventListener('change', async () => {
      const done = await call('video.playlistAdd', { id: c.dataset.list, video: v.id, on: c.checked });
      if (!done.ok) { toast(done.error); c.checked = !c.checked; return; }
      toast(c.checked ? 'Saved to ' + done.playlist.title + '.' : 'Taken out of ' + done.playlist.title + '.');
    }));
    box.querySelector('[data-list-new]').addEventListener('submit', async (e) => {
      e.preventDefault();
      const f = e.currentTarget;
      const done = await call('video.playlistMake', { title: f.title.value, open: !f.private.checked, video: v.id });
      if (!done.ok) { toast(done.error); return; }
      toast('Saved to ' + done.playlist.title + '.');
      saveBox(box, v);
    });
  }
  // Tell the server how long the video really played (for the uploader's stats): when it's paused
  // or ends, about once a minute while it plays, and when you leave the page.
  function countWatching(el, v) {
    let secs = 0, last = null;
    const send = () => {
      const n = Math.round(secs);
      if (n >= 1) { secs -= n; call('video.watched', { id: v.id, secs: n }).catch(() => {}); }
    };
    el.addEventListener('timeupdate', () => {
      const t = el.currentTime;
      if (last !== null && !el.paused && t > last && t - last < 2) secs += t - last;   // (seconds of the video seen)
      last = t;
      if (secs >= 60) send();
    });
    el.addEventListener('seeking', () => { last = null; });
    el.addEventListener('pause', send);
    el.addEventListener('ended', send);
    const leave = () => { send(); window.removeEventListener('hashchange', leave); document.removeEventListener('visibilitychange', hidden); };
    const hidden = () => { if (document.visibilityState === 'hidden') send(); };
    window.addEventListener('hashchange', leave);
    document.addEventListener('visibilitychange', hidden);
  }

  pages.videos = async () => {
    const q = params();
    const staff = signedIn() && me().staff;
    if (q.get('sort') === 'pending' && staff) {
      const r = await pageCall('video.pending', {});
      show(html`${hero}<div class="box"><h2 class="boxhead">Waiting for a staff check</h2>
        <p class="small muted">Videos from people who aren't Verified wait here. Open one, watch it, then let it through or turn it down.</p>
        ${r.ok ? (r.videos.length ? html`<div class="video-grid">${r.videos.map(card)}</div>` : html`<p class="muted">Nothing waiting. Nice!</p>`)
          : html`<p class="error">${r.error}</p>`}</div>`);
      return;
    }
    if (q.get('by') === 'me' && !signedIn()) { show(html`${hero}${needSignIn('see your videos')}`); return; }
    const by = q.get('by') === 'me' ? me().userId : q.get('by') || '';
    const args = { sort: q.get('sort') || 'new', cat: q.get('cat') || '', tag: q.get('tag') || '', q: q.get('q') || '', by, page: Number(q.get('page') || 1) };
    const r = await pageCall('video.list', args);
    if (!r.ok) { show(html`${hero}<div class="box"><p class="error">${r.error}</p></div>`); return; }
    // A row of pill "chips" for the categories (it scrolls sideways when there are too many).
    const sortName = (SORTS.find(([k]) => k === args.sort) || SORTS[0])[1];
    const chips = html`<div class="video-chips" role="list">
      <a role="listitem" class="video-chip ${args.cat ? '' : 'on'}" href="${feedLink(q, { cat: '' })}">All</a>${Object.entries(VIDEO_CAT_NAMES).map(([k, n]) =>
      html`<a role="listitem" class="video-chip ${args.cat === k ? 'on' : ''}" href="${feedLink(q, { cat: k })}">${n}</a>`)}</div>`;
    const sortPick = html`<div class="video-sorts">${SORTS.map(([k, label]) =>
      html`<a class="video-sort ${args.sort === k ? 'on' : ''}" href="${feedLink(q, { sort: k === 'new' ? '' : k })}">${label}</a>`)}</div>`;
    const channel = by && r.videos[0] ? r.videos[0].by : null;
    const title = q.get('by') === 'me' ? 'My videos' : channel ? channel.name : args.tag ? 'Tagged #' + args.tag : args.q ? 'Results for "' + args.q + '"'
      : args.sort !== 'new' ? sortName : '';
    show(html`<form class="video-search" data-video-search role="search"><input type="search" name="q" value="${args.q}" placeholder="Search videos" aria-label="Search videos">
        <button class="video-search-go" title="Search" aria-label="Search">&#128269;</button></form>
      ${chips}
      ${channel && q.get('by') !== 'me' ? html`<div class="video-channel-head">${face(channel, 72)}<div><h1>${channel.name}${verified(channel.verified)}</h1>
        <p class="small muted">${videoCount(channel.followers)} follower${channel.followers === 1 ? '' : 's'} &middot; ${r.total} video${r.total === 1 ? '' : 's'}</p>
        <p class="small"><a href="#/user/${channel.userId}">Profile</a> &middot; <a href="#/playlists?by=${channel.userId}">Playlists</a></p></div></div>`
        : title ? html`<h1 class="video-feed-title">${title} <span class="small muted">(${r.total})</span></h1>` : ''}
      ${q.get('by') === 'me' ? html`<p class="small"><a href="#/playlists?by=me">My playlists</a> &middot; <a href="#/videostats">My stats</a> &middot; <a href="#/videoupload">Upload a video</a></p>` : ''}
      ${(args.tag || by || args.q) ? html`<p class="small"><a href="#/videos">&laquo; Back to all videos</a></p>` : ''}
      ${sortPick}
      <div id="videoLiveRow"></div><div id="videoShortsRow"></div>
      ${r.videos.length ? html`<div class="video-grid">${r.videos.map(card)}</div>`
        : html`<p class="muted video-empty">No videos here yet. <a href="#/videoupload">Be the first to upload one!</a></p>`}
      <p class="video-pages">${r.page > 1 ? html`<a class="video-sort" href="${feedLink(q, { page: r.page - 1 })}">&laquo; Back</a> ` : ''}
        ${r.more ? html`<a class="video-sort" href="${feedLink(q, { page: r.page + 1 })}">More videos &raquo;</a>` : ''}</p>`);
    if (ctx.liveRow && !by && !args.q && !args.tag && args.page === 1) ctx.liveRow(document.getElementById('videoLiveRow'));   // (streams.js)
    if (!by && !args.q && !args.tag && !args.cat && args.page === 1) shortsRow(ctx, document.getElementById('videoShortsRow')).catch(() => {});   // (shorts.js)
    document.querySelector('[data-video-search]').addEventListener('submit', (e) => {
      e.preventDefault();
      location.hash = feedLink(q, { q: e.currentTarget.q.value.trim() });
    });
  };

  pages.watch = async (id) => {
    const listId = params().get('list') || '', auto = params().get('auto') === '1';
    const [r, pl] = await Promise.all([pageCall('video.get', { id }), listId ? pageCall('video.playlist', { id: listId }) : null]);
    const list = pl && pl.ok ? pl.playlist : null;
    if (!r.ok) { show(html`<h1>Videos</h1><p class="error">${r.error}</p><p><a href="#/videos">&laquo; Back to videos</a></p>`); return; }
    const v = r.video;
    const staff = signedIn() && me().staff;
    const reviewBox = v.state === 'uploading' ? html`<div class="box info"><b>This upload didn't finish.</b> Delete it and upload the video again.</div>`
      : v.review ? html`<div class="box info"><b>${v.review === 'pending' ? 'Waiting for a staff check.' : 'This didn\'t pass the staff check.'}</b>
        ${v.review === 'pending' ? ' Only you and staff can watch it until then.' : v.reviewNote ? html` Staff said: "${v.reviewNote}"` : ''}
        ${staff && v.review === 'pending' ? html`<p><button class="btn green small" data-video="ok">Let it through</button>
          <button class="btn red small" data-video="no">Turn it down</button></p>` : ''}</div>` : '';
    const open = v.state === 'ready' && !v.review;
    const comments = v.commentList.map((c) => html`<div class="video-comment"><a class="video-comment-face" href="#/user/${c.by.userId}">${face(c.by, 36)}</a><div class="video-comment-body"><p><a href="#/user/${c.by.userId}">${c.by.name}</a>${verified(c.by.verified)}
        <span class="small muted">${ago(c.at)}</span>
        ${c.canDelete ? html` <a href="#" class="small" data-video-uncomment="${c.id}">Delete</a>` : ''}
        ${signedIn() && c.by.id !== me().id ? reportLink('video', v.id + ':' + c.id, 'this comment by ' + c.by.name) : ''}</p>
      <p class="video-comment-text">${c.text}</p></div></div>`);
    const followBtn = signedIn() && !v.mine
      ? html`<button class="btn small ${v.following ? '' : 'blue'}" data-act="follow" data-op="${v.following ? 'follow.remove' : 'follow.add'}" data-user="${v.by.id}">${v.following ? 'Following' : 'Follow'}</button>` : '';
    showBare(html`<p class="small video-back"><a href="#/videos">&laquo; Videos</a></p>${reviewBox}
      <div class="video-watch video-watch-areas" id="videoWatch">
        <div class="video-stage video-player-stage">${v.src ? html`<video id="videoPlayer" playsinline preload="metadata" src="${v.src}" ${v.poster ? html`poster="${v.poster}"` : ''}></video>`
          : html`<span class="video-nopic">&#9654;</span>`}</div>
        <div class="video-main">
          <h1 class="video-title">${v.title}</h1>
          <div class="video-bar">
            <span class="video-channel"><a class="video-channel-face" href="#/videos?by=${v.by.userId}">${face(v.by, 40)}</a>
              <span class="video-channel-words">${person(v.by)}<span class="small muted">${videoCount(v.by.followers)} follower${v.by.followers === 1 ? '' : 's'}</span></span> ${followBtn}</span>
            <span class="video-actions"><button class="btn small ${v.liked ? 'red' : ''}" data-video="like" ${open ? '' : 'disabled'}>&#128077; ${v.liked ? 'Liked' : 'Like'} (${videoCount(v.likes)})</button>
              <button class="btn small" data-video="save" ${open || v.mine ? '' : 'disabled'}>&#10010; Save</button>
              <button class="btn small" data-video="share" ${open ? '' : 'disabled'}>Share</button>
              ${v.src && signedIn() ? html`<button class="btn small" data-video="together" title="Watch it at the same time as your friends">&#127871; Watch together</button>` : ''}</span>
          </div>
          <div class="video-save box" id="videoSave" hidden></div>
          ${v.game ? html`<div class="video-game box">
            <a class="video-game-pic" href="#/game/${v.game.id}">${v.game.thumb ? html`<img src="${v.game.thumb}" alt="${v.game.name}" loading="lazy">` : html`<span>&#127918;</span>`}</a>
            <div class="video-game-words"><span class="small muted">Game in this video</span><br><a href="#/game/${v.game.id}"><b>${v.game.name}</b></a>
              <span class="small muted">by ${v.game.by} &middot; ${videoCount(v.game.plays)} visit${v.game.plays === 1 ? '' : 's'}</span></div>
            <a class="btn green" href="#/game/${v.game.id}">&#9654; Play this game</a></div>` : ''}
          <div class="video-about">
            <p class="small"><b>${videoCount(v.views)} views</b> &middot; ${ago(v.at)}${v.edited ? ' (edited)' : ''} &middot;
              <a href="#/videos?cat=${v.cat}">${VIDEO_CAT_NAMES[v.cat] || 'Other'}</a>
              ${v.tags.map((t) => html` <a class="video-tag" href="#/videos?tag=${t}">#${t}</a>`)}</p>
            ${v.text ? html`<p class="video-text">${v.text}</p>` : ''}
            <p class="small"><a href="#/videos?by=${v.by.userId}">More from ${v.by.name}</a>
              ${v.mine ? html` &middot; <a href="#" data-video="edit">Edit</a>` : ''}
              ${v.canDelete ? html` &middot; <a href="#" data-video="delete">Delete</a>` : ''}
              ${signedIn() && !v.mine ? html` &middot; ${reportLink('video', v.id, 'the video "' + v.title + '"')}` : ''}</p>
          </div>
          <div class="video-comments"><h2 class="video-comments-head">${v.commentList.length} Comment${v.commentList.length === 1 ? '' : 's'}</h2>
            ${!open ? html`<p class="muted small">Comments open once everyone can watch it.</p>`
              : signedIn() ? html`<form class="form" data-video-comment><textarea name="text" maxlength="1000" rows="3" placeholder="Say something nice (or useful)" required></textarea>
                <p><button class="btn green">Post comment</button></p></form>` : needSignIn('comment')}
            ${comments.length ? comments : html`<p class="muted small">No comments yet.</p>`}</div>
        </div>
        <aside class="video-next">${list ? playlistPanel(list, v.id) : ''}<h2 class="video-next-head">Up next</h2><div id="videoNext" class="small muted">Loading...</div></aside>
      </div>`);

    // The player (videoplayer.js): its own controls, keys, theater mode, and picking up where you left off.
    const playerVideo = document.getElementById('videoPlayer');
    if (playerVideo) gbPlayer(playerVideo, { id: v.id, title: v.title, by: v.by.name, poster: v.poster,
      onTheater: (on) => document.getElementById('videoWatch')?.classList.toggle('theater', on) });
    if (playerVideo && open) countWatching(playerVideo, v);
    // Playing a playlist: the next one starts when this one ends.
    const nextInList = list ? list.videos[list.videos.findIndex((x) => x.id === v.id) + 1] : null;
    if (playerVideo && list) {
      if (auto) playerVideo.play().catch(() => {});   // (the browser may want a tap first)
      playerVideo.addEventListener('ended', () => {
        if (nextInList && location.hash.startsWith('#/watch/' + encodeURIComponent(id))) location.hash = watchLink(nextInList.id, list.id, true);
      });
    }
    const listBox = document.querySelector('.video-playlist-list .on');
    if (listBox) listBox.scrollIntoView({ block: 'nearest' });

    // Up next: more from the same person first, then what's popular.
    Promise.all([call('video.list', { by: v.by.userId }), call('video.list', { sort: 'week' }), call('video.list', { sort: 'top' })]).then((lists) => {
      const box = document.getElementById('videoNext');
      if (!box) return;
      const seen = new Set([v.id]), next = [];
      for (const l of lists) for (const x of (l.ok ? l.videos : [])) if (!seen.has(x.id) && !x.review && x.state === 'ready' && next.length < 10) { seen.add(x.id); next.push(x); }
      box.className = 'video-next-list';
      box.innerHTML = (next.length ? html`${next.map(card)}` : html`<p class="small muted">Nothing else yet.</p>`).s;
    });

    const again = () => pages.watch(id);
    document.querySelectorAll('[data-video]').forEach((b) => b.addEventListener('click', async (e) => {
      e.preventDefault();
      const what = b.dataset.video;
      if (what === 'like') {
        if (!signedIn()) { toast('Sign up to like videos.'); return; }
        const done = await call('video.like', { id, on: !v.liked });
        if (!done.ok) { toast(done.error); return; }
        again();
      } else if (what === 'save') {
        if (!signedIn()) { toast('Sign up to save videos to playlists.'); return; }
        const box = document.getElementById('videoSave');
        if (!box.hidden) { box.hidden = true; return; }
        box.hidden = false;
        saveBox(box, v);
      } else if (what === 'together') {
        if (ctx.watchTogether) ctx.watchTogether('video', id);   // together.js: start a watch party
      } else if (what === 'share') {
        // The /videos/<id> address (worker/seo.js), not #/watch/: chat apps and search engines never
        // see what's after "#", so only this one shows the video right in Discord, Telegram, X...
        const link = location.origin + '/videos/' + encodeURIComponent(id);
        try { await navigator.clipboard.writeText(link); toast('Link copied!'); } catch { prompt('Copy this link:', link); }
      } else if (what === 'delete') {
        if (!confirm('Delete "' + v.title + '" for good?')) return;
        const done = await call('video.delete', { id });
        if (!done.ok) { toast(done.error); return; }
        toast('Deleted.');
        location.hash = '#/videos?by=me';
      } else if (what === 'edit') {
        location.hash = '#/videoupload?edit=' + encodeURIComponent(id);
      } else if (what === 'ok' || what === 'no') {
        const note = what === 'no' ? prompt('Why? (the uploader sees this)') : '';
        if (note === null) return;
        const done = await call('video.review', { id, ok: what === 'ok', note });
        if (!done.ok) { toast(done.error); return; }
        again();
      }
    }));
    const form = document.querySelector('[data-video-comment]');
    if (form) form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('video.comment', { id, text: form.text.value });
      if (!done.ok) { toast(done.error); return; }
      again();
    });
    document.querySelectorAll('[data-video-uncomment]').forEach((a) => a.addEventListener('click', async (e) => {
      e.preventDefault();
      if (!confirm('Delete this comment?')) return;
      const done = await call('video.uncomment', { id, comment: a.dataset.videoUncomment });
      if (!done.ok) { toast(done.error); return; }
      again();
    }));
  };

  // Someone's playlists. Yours (by=me): all of them, and a box to make a new one.
  pages.playlists = async () => {
    const q = params();
    const mine = !q.get('by') || q.get('by') === 'me' || (signedIn() && String(me().userId) === q.get('by'));
    if (mine && !signedIn()) { show(html`${hero}${needSignIn('make playlists')}`); return; }
    const r = await pageCall('video.playlists', mine ? {} : { by: q.get('by') });
    if (!r.ok) { show(html`${hero}<div class="box"><p class="error">${r.error}</p></div>`); return; }
    const who = mine ? null : r.playlists[0] ? r.playlists[0].by : null;
    show(html`${hero}<div class="box"><h2 class="boxhead">${mine ? 'My playlists' : who ? who.name + '\'s playlists' : 'Playlists'} <span class="small muted">(${r.playlists.length})</span></h2>
      ${mine ? html`<form class="row video-save-new" data-list-new><input type="text" name="title" maxlength="100" placeholder="New playlist name" required style="flex:1">
          <label class="small"><input type="checkbox" name="private"> Private</label> <button class="btn small green">Make a playlist</button></form>
        <p class="small muted">Tip: press <b>&#10010; Save</b> under any video to put it in a playlist.</p>` : ''}
      ${r.playlists.length ? html`<div class="video-grid">${r.playlists.map(listCard)}</div>`
        : html`<p class="muted">${mine ? 'No playlists yet.' : 'No public playlists yet.'}</p>`}
      <p class="small"><a href="#/videos">&laquo; Back to videos</a></p></div>`);
    const form = document.querySelector('[data-list-new]');
    if (form) form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('video.playlistMake', { title: form.title.value, open: !form.private.checked });
      if (!done.ok) { toast(done.error); return; }
      location.hash = '#/playlist/' + done.playlist.id;
    });
  };

  // One playlist: play all, and (yours) change its name, move videos, take them out.
  pages.playlist = async (id) => {
    const r = await pageCall('video.playlist', { id });
    if (!r.ok) { show(html`<h1>Playlist</h1><p class="error">${r.error}</p><p><a href="#/videos">&laquo; Back to videos</a></p>`); return; }
    const p = r.playlist;
    const canDelete = p.mine || (signedIn() && me().staff);
    showBare(html`<p class="small video-back"><a href="#/videos">&laquo; Videos</a></p>
      <div class="video-playlist-page">
        <div class="box video-playlist-head">
          <span class="video-thumb">${p.poster ? html`<img src="${p.poster}" alt="${p.title}">` : html`<span class="video-nopic">&#9776;</span>`}</span>
          <h1 class="video-title">${p.title}</h1>
          <p class="small">${person(p.by)}</p>
          <p class="small muted">${p.count} video${p.count === 1 ? '' : 's'} &middot; ${listTime(p.secs)} &middot; ${p.open ? 'Public' : 'Private'}${p.edited ? html` &middot; updated ${ago(p.edited)}` : ''}</p>
          ${p.text ? html`<p class="video-text">${p.text}</p>` : ''}
          <p>${p.first ? html`<a class="btn green" href="${watchLink(p.first, p.id, true)}">&#9654; Play all</a>` : ''}
            <button class="btn small" data-list-act="share" ${p.open ? '' : 'disabled'}>Share</button></p>
          ${p.mine ? html`<details class="video-playlist-edit"><summary class="small">Change name or who can see it</summary>
            <form class="form" data-list-edit><p><input type="text" name="title" maxlength="100" required value="${p.title}" style="width:100%"></p>
              <p><textarea name="text" maxlength="1000" rows="3" placeholder="What's it about? (optional)" style="width:100%">${p.text}</textarea></p>
              <p><label><input type="radio" name="open" value="1" ${p.open ? 'checked' : ''}> Public</label>
                <label><input type="radio" name="open" value="0" ${p.open ? '' : 'checked'}> Private (only you)</label></p>
              <p><button class="btn green small">Save</button></p></form></details>` : ''}
          ${canDelete ? html`<p class="small"><a href="#" data-list-act="delete">Delete this playlist</a></p>` : ''}
          ${signedIn() && !p.mine && p.open ? html`<p class="small"><a href="#/playlists?by=${p.by.userId}">More playlists from ${p.by.name}</a></p>` : ''}
        </div>
        <div class="box video-playlist-items">${p.videos.length ? p.videos.map((v, i) => html`<div class="video-playlist-row">
            <span class="video-playlist-n">${i + 1}</span>
            <a class="video-card" href="${watchLink(v.id, p.id)}"><span class="video-thumb">${v.poster ? html`<img loading="lazy" src="${v.poster}" alt="${v.title}">` : html`<span class="video-nopic">&#9654;</span>`}
              ${v.secs ? html`<span class="video-time">${videoTime(v.secs)}</span>` : ''}</span>
              <span class="video-card-text"><b>${v.title}</b><span class="small muted">${v.by.name} &middot; ${videoCount(v.views)} views &middot; ${ago(v.at)}</span></span></a>
            ${p.mine ? html`<span class="video-playlist-tools">
              <button class="btn small" title="Move up" data-move="${v.id}" data-to="${i - 1}" ${i ? '' : 'disabled'}>&#9650;</button>
              <button class="btn small" title="Move down" data-move="${v.id}" data-to="${i + 1}" ${i < p.videos.length - 1 ? '' : 'disabled'}>&#9660;</button>
              <button class="btn small" title="Take out" data-out="${v.id}">&#10005;</button></span>` : ''}</div>`)
          : html`<p class="muted">No videos in here yet.${p.mine ? html` Press <b>&#10010; Save</b> under a video to add it.` : ''}</p>`}</div>
      </div>`);
    const again = () => pages.playlist(id);
    document.querySelectorAll('[data-move]').forEach((b) => b.addEventListener('click', async () => {
      const done = await call('video.playlistMove', { id, video: b.dataset.move, to: Number(b.dataset.to) });
      if (!done.ok) { toast(done.error); return; }
      again();
    }));
    document.querySelectorAll('[data-out]').forEach((b) => b.addEventListener('click', async () => {
      const done = await call('video.playlistAdd', { id, video: b.dataset.out, on: false });
      if (!done.ok) { toast(done.error); return; }
      again();
    }));
    document.querySelectorAll('[data-list-act]').forEach((b) => b.addEventListener('click', async (e) => {
      e.preventDefault();
      if (b.dataset.listAct === 'share') {
        const link = location.origin + '/app/#/playlist/' + encodeURIComponent(id);
        try { await navigator.clipboard.writeText(link); toast('Link copied!'); } catch { prompt('Copy this link:', link); }
      } else if (b.dataset.listAct === 'delete') {
        if (!confirm('Delete the playlist "' + p.title + '"? (The videos stay.)')) return;
        const done = await call('video.playlistDelete', { id });
        if (!done.ok) { toast(done.error); return; }
        toast('Deleted.');
        location.hash = '#/playlists?by=me';
      }
    }));
    const edit = document.querySelector('[data-list-edit]');
    if (edit) edit.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('video.playlistEdit', { id, title: edit.title.value, text: edit.text.value, open: edit.open.value === '1' });
      if (!done.ok) { toast(done.error); return; }
      toast('Saved.');
      again();
    });
  };

  // Creator stats (worker/video-stats.js): how your videos are doing.
  pages.videostats = async () => {
    if (!signedIn()) { show(html`${hero}${needSignIn('see your video stats')}`); return; }
    const days = [7, 28, 90].includes(Number(params().get('days'))) ? Number(params().get('days')) : 28;
    const r = await pageCall('video.stats', { days });
    if (!r.ok) { show(html`${hero}<div class="box"><p class="error">${r.error}</p></div>`); return; }
    const t = r.totals;
    const tile = (n, label) => html`<div class="video-stat"><b>${n}</b><span class="small muted">${label}</span></div>`;
    const rangeBar = html`<div class="video-tabs">${[[7, 'Last 7 days'], [28, 'Last 28 days'], [90, 'Last 90 days']].map(([d, label]) =>
      html`<a class="btn small ${days === d ? 'blue' : ''}" href="#/videostats${d === 28 ? '' : '?days=' + d}">${label}</a> `)}</div>`;
    show(html`${hero}<div class="box"><h2 class="boxhead">My video stats</h2>
      <p class="small muted">How your videos are doing. Views and watch time from you don't count. Views each day and watch time are counted from this update on, so older days look quiet.</p>
      ${rangeBar}
      <div class="video-stat-tiles">
        ${tile(videoCount(t.rangeViews), 'views in these ' + days + ' days')}
        ${tile(watchHours(t.rangeWatched), 'watch time in these ' + days + ' days')}
        ${tile(videoCount(t.views), 'views, all time')}
        ${tile(videoCount(t.likes), 'likes')}
        ${tile(videoCount(t.comments), 'comments')}
        ${tile(videoCount(t.followers), 'followers')}
      </div>
      <h3>Views each day</h3>${barChart(r.days, (d) => d.views, (n) => videoCount(n) + ' views')}
      <h3>Watch time each day</h3>${barChart(r.days, (d) => d.secs / 60, (n) => Math.round(n) + ' min')}
      <h3>Your videos <span class="small muted">(${t.videos})</span></h3>
      ${r.videos.length ? html`<div class="video-stat-table-wrap"><table class="video-stat-table"><thead><tr><th>Video</th><th>Views (${days} days)</th><th>Views (all)</th>
          <th>Watch time</th><th>People stay</th><th>Likes</th><th>Comments</th></tr></thead><tbody>
        ${r.videos.map((v) => html`<tr><td><a href="#/watch/${v.id}">${v.title}</a>${v.review ? html` <span class="video-flag small">${flag(v)}</span>` : ''}
            <br><span class="small muted">${ago(v.at)}${v.secs ? ' \u00b7 ' + videoTime(v.secs) : ''}</span></td>
          <td>${videoCount(v.rangeViews)}</td><td>${videoCount(v.views)}</td><td>${watchHours(v.watched)}</td>
          <td>${v.avgSecs ? html`${videoTime(v.avgSecs)}${v.avgPart ? html` <span class="small muted">(${Math.round(v.avgPart * 100)}%)</span>` : ''}` : '-'}</td>
          <td>${videoCount(v.likes)}</td><td>${videoCount(v.comments)}</td></tr>`)}</tbody></table></div>`
        : html`<p class="muted">You haven't uploaded any videos yet. <a href="#/videoupload">Upload one!</a></p>`}
      </div>`);
  };

  pages.videoupload = async () => {
    if (!signedIn()) { show(html`${hero}${needSignIn('upload videos')}`); return; }
    const editId = params().get('edit') || '';
    let old = null;
    if (editId) {
      const r = await pageCall('video.get', { id: editId });
      if (!r.ok || !r.video.mine) { show(html`<h1>Edit video</h1><p class="error">${r.ok ? 'Only the uploader can change this.' : r.error}</p>`); return; }
      old = r.video;
    }
    const waits = !me().verified && !me().staff;
    show(html`<div class="box video-upload"><h2 class="boxhead">${old ? 'Edit your video' : 'Upload a video'}</h2>
      ${old ? '' : html`<p class="small muted">MP4, MOV or WebM, up to ${kMostBytes >> 20} MB. It's free.
        Only upload videos you made yourself (or have the right to share), and follow the <a href="#/terms">rules</a>.
        Tall videos (filmed with the phone upright) of a minute or less also show up in <a href="#/shorts">Shorts</a>.
        ${waits ? 'Staff check new videos from people who aren\'t Verified before everyone can watch them.' : ''}</p>`}
      <form class="form" data-video-upload>
        ${old ? (old.poster ? html`<p><img class="video-preview" src="${old.poster}" alt="${old.title || 'Video picture'}"></p>` : '')
          : html`<p><input type="file" name="file" accept="video/mp4,video/webm,video/quicktime,.mp4,.mov,.webm,.m4v" required></p>
            <p><video class="video-preview" id="videoPreview" controls muted playsinline hidden></video></p>`}
        <p><label>Title<br><input type="text" name="title" maxlength="100" required value="${old ? old.title : ''}" style="width:100%"></label></p>
        <p><label>Category<br><select name="cat">${Object.entries(VIDEO_CAT_NAMES).map(([k, n]) =>
          html`<option value="${k}" ${old && old.cat === k ? 'selected' : ''}>${n}</option>`)}</select></label></p>
        <p><label>Tags <span class="small muted">(up to 10, split by spaces or commas)</span><br>
          <input type="text" name="tags" maxlength="250" value="${old ? old.tags.join(' ') : ''}" placeholder="speedrun funny obby" style="width:100%"></label></p>
        <p><label>Description <span class="small muted">(optional)</span><br><textarea name="text" maxlength="3000" rows="5" style="width:100%">${old ? old.text : ''}</textarea></label></p>
        <p><label>Game in this video <span class="small muted">(optional: paste a public game's link or number, and a "Play this game" button shows under the video)</span><br>
          <input type="text" name="game" maxlength="200" value="${old && old.game ? old.game.id : ''}" placeholder="https://gutsandbolts.net/app/#/game/12" style="width:100%"></label></p>
        <p><label>Picture <span class="small muted">(optional: we take one from the video if you don't pick one)</span><br>
          <input type="file" name="pic" accept="image/png,image/jpeg,image/webp"></label></p>
        <div class="video-progress" id="videoProgress" hidden><span></span></div>
        <p><button class="btn green">${old ? 'Save' : 'Upload'}</button> <span id="videoMsg" class="small"></span></p>
      </form></div>`);
    const form = document.querySelector('[data-video-upload]');
    const msg = document.getElementById('videoMsg');
    const say = (text, bad) => { msg.textContent = text; msg.className = 'small' + (bad ? ' error' : ''); };
    let picked = null;   // what lookAtVideo found out
    if (form.file) form.file.addEventListener('change', async () => {
      picked = null;
      const file = form.file.files[0];
      if (!file) return;
      if (file.size > kMostBytes) { say('That video is too big (the most is ' + (kMostBytes >> 20) + ' MB). Try a shorter one, or save it smaller.', true); return; }
      say('Looking at it...');
      picked = await lookAtVideo(file);
      if (!form.title.value) form.title.value = file.name.replace(/\.[a-z0-9]+$/i, '').replace(/[_-]+/g, ' ').slice(0, 100);
      const pv = document.getElementById('videoPreview');
      pv.src = picked.url; pv.hidden = false;
      say(picked.unplayable ? 'This browser can\'t play that video, so others may not be able to either. MP4 works best.' : 'Ready: ' + videoTime(picked.secs) + ' long.', picked.unplayable);
    });
    // A picture they picked themselves, made small like the one from the video.
    const ownPicture = async () => {
      const f = form.pic.files[0];
      if (!f) return null;
      const url = URL.createObjectURL(f);
      try {
        const img = await new Promise((ok, bad) => { const i = new Image(); i.onload = () => ok(i); i.onerror = () => bad(new Error('That picture won\'t open.')); i.src = url; });
        return await snapshot(img, img.naturalWidth, img.naturalHeight);
      } finally { URL.revokeObjectURL(url); }
    };
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const btn = form.querySelector('button');
      const words = { title: form.title.value, cat: form.cat.value, tags: form.tags.value, text: form.text.value };
      // (only sent when it changed, so a game that went private for a while isn't taken off by saving)
      if (!old || form.game.value.trim() !== (old.game ? old.game.id : '')) words.game = form.game.value.trim();
      let pic = null;
      try { pic = await ownPicture(); } catch (err) { say(err.message, true); return; }
      if (old) {
        btn.disabled = true; say('Saving...');
        const r = await call('video.edit', Object.assign({ id: old.id, thumb: pic ? await blobB64(pic) : '' }, words));
        btn.disabled = false;
        if (!r.ok) { say(r.error, true); return; }
        toast('Saved.');
        location.hash = '#/watch/' + old.id;
        return;
      }
      const file = form.file.files[0];
      if (!file || !picked) { say('Pick a video first.', true); return; }
      btn.disabled = true; say('Getting ready...');
      const thumb = pic || picked.thumb;
      const start = await call('video.start', Object.assign(words, { size: file.size, secs: Math.round(picked.secs || 0), w: Math.round(picked.w || 0), h: Math.round(picked.h || 0),   // (whole numbers: gb.js signs numbers without their decimals)
        thumb: thumb ? await blobB64(thumb) : '' }));
      if (!start.ok) { btn.disabled = false; say(start.error, true); return; }
      const bar = document.getElementById('videoProgress');
      bar.hidden = false;
      const done = await sendFile(start.upload, file, (k) => {
        bar.firstElementChild.style.width = Math.round(k * 100) + '%';
        say('Uploading... ' + Math.round(k * 100) + '%');
      });
      btn.disabled = false;
      if (!done.ok) { say(done.error, true); return; }
      toast(done.video.review ? 'Uploaded! Staff will check it soon, then everyone can watch it.' : 'Uploaded!');
      location.hash = '#/watch/' + done.video.id;
    });
  };

  return pages;
}
