// G&B Videos' Shorts: a phone-style feed of short, tall videos you swipe through.
//   #/shorts[?sort=new|top]      the feed (newest first, or most liked)
//   #/shorts/<id>[?sort=]        the feed, starting with that Short (what Share links to)
// A Short is any public video taller than it is wide and at most a minute long (worker/videos.js
// isShort). It's the same file as on the watch page, so Shorts cost nothing extra to keep.
// app.js hands over its helpers with shortsPages(ctx); videos.js shows a row of them on Videos' home
// with shortsRow(ctx, box).

import { videoCount } from './videos.js';

const kRow = 12;   // Shorts in the row on Videos' home

// A tall card, for the row on Videos' home.
const shortCard = (html, v, sort) => html`<a class="short-card" href="#/shorts/${encodeURIComponent(v.id)}${sort && sort !== 'new' ? '?sort=' + sort : ''}">
  <span class="short-card-pic">${v.poster ? html`<img loading="lazy" src="${v.poster}" alt="${v.title}">` : html`<span class="video-nopic">&#9654;</span>`}</span>
  <b>${v.title}</b><span class="small muted">${videoCount(v.views)} views</span></a>`;

// The row of Shorts on Videos' home (nothing at all when there aren't any yet).
export async function shortsRow(ctx, box) {
  if (!box) return;
  const r = await ctx.call('video.list', { shape: 'short', sort: 'week', page: 1 });
  let list = r.ok ? r.videos : [];
  if (list.length < 4) {   // a quiet week: newest instead
    const n = await ctx.call('video.list', { shape: 'short', sort: 'new', page: 1 });
    if (n.ok && n.videos.length > list.length) list = n.videos;
  }
  if (!list.length || !box.isConnected) return;
  box.innerHTML = ctx.html`<div class="box shorts-row"><h2 class="boxhead">&#9889; Shorts <a class="small" href="#/shorts">Watch them all &raquo;</a></h2>
    <div class="shorts-row-list">${list.slice(0, kRow).map((v) => shortCard(ctx.html, v))}</div></div>`.s;
}

export function shortsPages(ctx) {
  const { html, show, call, pageCall, signedIn, toast, verified } = ctx;
  const pages = {};

  pages.shorts = async (first = '') => {
    const q = new URLSearchParams(location.hash.split('?')[1] || '');
    const sort = q.get('sort') === 'top' ? 'top' : 'new';
    const [r, one] = await Promise.all([pageCall('video.list', { shape: 'short', sort, page: 1 }),
      first ? call('video.get', { id: first, quiet: true }) : null]);
    if (!r.ok) { show(html`<h1>Shorts</h1><p class="error">${r.error}</p>`); return; }
    const list = r.videos.slice();
    if (one && one.ok && one.video.short && one.video.src) {   // a shared Short goes first
      const at = list.findIndex((x) => x.id === one.video.id);
      if (at >= 0) list.splice(at, 1);
      list.unshift(one.video);
    }
    let page = r.page, more = r.more, loading = false;
    const tabs = html`<div class="shorts-tabs">
      <a class="btn small ${sort === 'new' ? 'blue' : ''}" href="#/shorts">Newest</a>
      <a class="btn small ${sort === 'top' ? 'blue' : ''}" href="#/shorts?sort=top">Most liked</a>
      <a class="btn small" href="#/videos">&laquo; Videos</a>
      <a class="btn small green" href="#/videoupload">Upload a Short</a></div>`;
    if (!list.length) {
      show(html`<h1>Shorts</h1>${tabs}<div class="box"><p class="muted">No Shorts yet. A Short is a tall video (filmed on a phone held upright), a minute or less.
        <a href="#/videoupload">Upload one</a> and it shows up here.</p></div>`);
      return;
    }
    show(html`<h1 class="shorts-title">Shorts</h1>${tabs}
      <div class="shorts-feed" id="shortsFeed" tabindex="0" aria-label="Shorts. Scroll or use the arrow keys for the next one."></div>
      <p class="small muted shorts-help">Scroll, swipe or use the &uarr; &darr; keys. Tap a video to pause it.</p>`);
    const feed = document.getElementById('shortsFeed');
    let muted = true;   // browsers only start videos by themselves without sound; one tap on the speaker turns it on for all

    const item = (v) => html`<section class="short" data-id="${v.id}">
      <div class="short-stage">
        <video class="short-video" src="${v.src}" poster="${v.poster}" loop playsinline muted preload="none" aria-label="${v.title}"></video>
        <button class="short-paused" type="button" tabindex="-1" aria-hidden="true">&#9654;</button>
        <div class="short-words">
          <a class="short-by" href="#/videos?by=${v.by.userId}">@${v.by.username || v.by.name}</a>${verified(v.by.verified)}
          <b class="short-name">${v.title}</b>
          <span class="small">${videoCount(v.views)} views</span>
        </div>
      </div>
      <div class="short-side">
        <button class="short-btn" type="button" data-short="like" aria-pressed="false" title="Like"><span>&#9829;</span><small data-likes>${videoCount(v.likes)}</small></button>
        <a class="short-btn" href="#/watch/${encodeURIComponent(v.id)}" title="Comments"><span>&#128172;</span><small>${videoCount(v.comments)}</small></a>
        <button class="short-btn" type="button" data-short="share" title="Copy a link"><span>&#128279;</span><small>Share</small></button>
        <button class="short-btn" type="button" data-short="sound" title="Sound on or off"><span data-sound>&#128263;</span><small>Sound</small></button>
      </div></section>`;
    const add = (vs) => feed.insertAdjacentHTML('beforeend', vs.map((v) => item(v).s).join(''));
    add(list);

    // Only the Short on screen plays; the next one gets ready. The first time one shows, it counts as a
    // view (video.get) and we learn whether you liked it. How long it really played goes to the
    // uploader's stats (video.watched), like on the watch page.
    const seen = new Set();
    const watched = new Map();   // id -> seconds not sent yet
    const sendWatched = (id) => {
      const n = Math.round(watched.get(id) || 0);
      if (n >= 1) { watched.set(id, 0); call('video.watched', { id, secs: n }).catch(() => {}); }
    };
    const playing = () => feed.querySelector('.short.on');
    function activate(sec) {
      if (!sec || sec.classList.contains('on')) return;
      const old = playing();
      if (old) { old.classList.remove('on'); const ov = old.querySelector('video'); ov.pause(); sendWatched(old.dataset.id); }
      sec.classList.add('on');
      const el = sec.querySelector('video');
      el.muted = muted;
      el.preload = 'auto';
      el.play().catch(() => sec.classList.add('paused'));
      const next = sec.nextElementSibling;
      if (next) next.querySelector('video').preload = 'metadata';
      const id = sec.dataset.id;
      if (!seen.has(id)) {
        seen.add(id);
        call('video.get', { id }).then((g) => {
          if (!g.ok) return;
          const like = sec.querySelector('[data-short="like"]');
          like.setAttribute('aria-pressed', g.video.liked ? 'true' : 'false');
          like.querySelector('[data-likes]').textContent = videoCount(g.video.likes);
        }).catch(() => {});
      }
      // Near the end of what's loaded: get the next page.
      const all = [...feed.children];
      if (more && !loading && all.indexOf(sec) >= all.length - 3) {
        loading = true;
        call('video.list', { shape: 'short', sort, page: page + 1 }).then((n) => {
          loading = false;
          if (!n.ok) return;
          page = n.page; more = n.more;
          const have = new Set([...feed.children].map((x) => x.dataset.id));
          add(n.videos.filter((v) => !have.has(v.id)));
        }).catch(() => { loading = false; });
      }
    }
    const watch = new IntersectionObserver((entries) => {
      for (const e of entries) if (e.isIntersecting && e.intersectionRatio >= 0.6) activate(e.target);
    }, { root: feed, threshold: [0.6] });
    const observeAll = () => feed.querySelectorAll('.short:not([data-watched])').forEach((s) => { s.dataset.watched = '1'; watch.observe(s); });
    observeAll();
    new MutationObserver(observeAll).observe(feed, { childList: true });
    activate(feed.firstElementChild);

    feed.addEventListener('timeupdate', (e) => {
      const el = e.target, sec = el.closest('.short');
      if (!sec || !sec.classList.contains('on')) return;
      const t = el.currentTime, last = Number(el.dataset.last);
      if (!Number.isNaN(last) && el.dataset.last !== '' && t > last && t - last < 2) watched.set(sec.dataset.id, (watched.get(sec.dataset.id) || 0) + (t - last));
      el.dataset.last = String(t);
      if ((watched.get(sec.dataset.id) || 0) >= 60) sendWatched(sec.dataset.id);
    }, true);
    feed.addEventListener('click', async (e) => {
      const sec = e.target.closest('.short');
      if (!sec) return;
      const btn = e.target.closest('[data-short]');
      const el = sec.querySelector('video');
      if (!btn) {   // a tap on the video: pause or play
        if (e.target.closest('a')) return;
        activate(sec);
        if (el.paused) { el.play().catch(() => {}); sec.classList.remove('paused'); } else { el.pause(); sec.classList.add('paused'); }
        return;
      }
      const id = sec.dataset.id;
      if (btn.dataset.short === 'sound') {
        muted = !muted;
        feed.querySelectorAll('video').forEach((v) => { v.muted = muted; });
        feed.querySelectorAll('[data-sound]').forEach((s) => { s.innerHTML = muted ? '&#128263;' : '&#128266;'; });
        if (!muted && el.paused && sec.classList.contains('on')) el.play().catch(() => {});
      } else if (btn.dataset.short === 'share') {
        const link = location.origin + location.pathname + '#/shorts/' + encodeURIComponent(id);
        try { await navigator.clipboard.writeText(link); toast('Link copied!'); } catch { toast(link, 8000); }
      } else if (btn.dataset.short === 'like') {
        if (!signedIn()) { toast('Sign up or log in to like Shorts.'); return; }
        const on = btn.getAttribute('aria-pressed') !== 'true';
        const r2 = await call('video.like', { id, on });
        if (!r2.ok) { toast(r2.error); return; }
        btn.setAttribute('aria-pressed', r2.liked ? 'true' : 'false');
        btn.querySelector('[data-likes]').textContent = videoCount(r2.likes);
      }
    });
    feed.addEventListener('keydown', (e) => {
      if (e.key !== 'ArrowDown' && e.key !== 'ArrowUp' && e.key !== 'PageDown' && e.key !== 'PageUp') return;
      e.preventDefault();
      const cur = playing() || feed.firstElementChild;
      const to = e.key === 'ArrowDown' || e.key === 'PageDown' ? cur.nextElementSibling : cur.previousElementSibling;
      if (to) to.scrollIntoView({ behavior: 'smooth', block: 'start' });
    });
    feed.focus({ preventScroll: true });
    // Leaving the page: stop the sound and send what's left of the watch time.
    const leave = () => {
      const cur = playing();
      if (cur) { cur.querySelector('video').pause(); sendWatched(cur.dataset.id); }
      watch.disconnect();
      window.removeEventListener('hashchange', leave);
    };
    window.addEventListener('hashchange', leave);
  };
  return pages;
}
