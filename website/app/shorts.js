// G&B Videos' Shorts: a phone-style feed of short, tall videos you swipe through.
//   #/shorts[?sort=new|top]      the feed (newest first, or most liked)
//   #/shorts/<id>[?sort=]        the feed, starting with that Short (what Share links to)
// A Short is any public video taller than it is wide and at most a minute long (worker/videos.js
// isShort). It's the same file as on the watch page, so Shorts cost nothing extra to keep.
// app.js hands over its helpers with shortsPages(ctx); videos.js shows a row of them on Videos' home
// with shortsRow(ctx, box).
//
// In the feed: a red line along the bottom shows how far in you are (tap it to jump); double-tap a
// Short to like it; the speech bubble opens its comments right there; Follow sits next to the name.
// Keys: up/down (next), space or K (pause), M (sound), L (like), C (comments). "Auto-next" plays the
// next Short when one ends instead of looping. Sound and Auto-next are remembered in this browser.

import { videoCount } from './videos.js';

const kRow = 12;   // Shorts in the row on Videos' home
const kSoundKey = 'gb.shortsSound', kAutoKey = 'gb.shortsAuto';   // (localStorage: 'on' / 'on')
const remembered = (k) => { try { return localStorage.getItem(k) === 'on'; } catch { return false; } };
const remember = (k, on) => { try { if (on) localStorage.setItem(k, 'on'); else localStorage.removeItem(k); } catch { /* private window */ } };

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
  const me = () => (ctx.me ? ctx.me() : null) || {};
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
      <a class="btn small green" href="#/videoupload">Upload a Short</a>
      <label class="shorts-auto small"><input type="checkbox" data-shorts-auto ${remembered(kAutoKey) ? 'checked' : ''}> Auto-next</label></div>`;
    if (!list.length) {
      show(html`<h1>Shorts</h1>${tabs}<div class="box"><p class="muted">No Shorts yet. A Short is a tall video (filmed on a phone held upright), a minute or less.
        <a href="#/videoupload">Upload one</a> and it shows up here.</p></div>`);
      return;
    }
    show(html`<h1 class="shorts-title">Shorts</h1>${tabs}
      <div class="shorts-feed" id="shortsFeed" tabindex="0" aria-label="Shorts. Scroll or use the arrow keys for the next one."></div>
      <p class="small muted shorts-help">Scroll, swipe or use the &uarr; &darr; keys. Tap to pause, double-tap to like.
        Keys: <kbd>K</kbd> pause, <kbd>M</kbd> sound, <kbd>L</kbd> like, <kbd>C</kbd> comments.</p>`);
    const feed = document.getElementById('shortsFeed');
    // Browsers only start videos by themselves without sound; one tap on the speaker turns it on for
    // all of them (and it's remembered, though a browser may still ask for one tap first).
    let muted = !remembered(kSoundKey);
    let autoNext = remembered(kAutoKey);

    const item = (v) => html`<section class="short" data-id="${v.id}">
      <div class="short-stage">
        <video class="short-video" src="${v.src}" poster="${v.poster}" ${autoNext ? '' : 'loop'} playsinline muted preload="none" aria-label="${v.title}"></video>
        <button class="short-paused" type="button" tabindex="-1" aria-hidden="true">&#9654;</button>
        <span class="short-heart" aria-hidden="true">&#9829;</span>
        <div class="short-words">
          <span class="short-who"><a class="short-by" href="#/videos?by=${v.by.userId}">@${v.by.username || v.by.name}</a>${verified(v.by.verified)}
            ${signedIn() && v.by.id !== me().id ? html`<button class="short-follow" type="button" data-short="follow" data-user="${v.by.id}" hidden>Follow</button>` : ''}</span>
          <b class="short-name">${v.title}</b>
          <span class="small">${videoCount(v.views)} views</span>
        </div>
        <div class="short-progress" role="slider" aria-label="How far into this Short" aria-valuemin="0" aria-valuemax="100" aria-valuenow="0" tabindex="-1"><i></i></div>
        <div class="short-comments" hidden></div>
      </div>
      <div class="short-side">
        <button class="short-btn" type="button" data-short="like" aria-pressed="false" title="Like"><span>&#9829;</span><small data-likes>${videoCount(v.likes)}</small></button>
        <button class="short-btn" type="button" data-short="comments" aria-expanded="false" title="Comments"><span>&#128172;</span><small data-comments>${videoCount(v.comments)}</small></button>
        <button class="short-btn" type="button" data-short="share" title="Copy a link"><span>&#128279;</span><small>Share</small></button>
        <button class="short-btn" type="button" data-short="sound" title="Sound on or off"><span data-sound>${muted ? html`&#128263;` : html`&#128266;`}</span><small>Sound</small></button>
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
    const setFollow = (btn, on) => { btn.dataset.on = on ? '1' : ''; btn.textContent = on ? 'Following' : 'Follow'; btn.classList.toggle('on', !!on); };
    // Like (or unlike) a Short; a double-tap only ever likes.
    async function like(sec, want) {
      if (!signedIn()) { toast('Sign up or log in to like Shorts.'); return; }
      const btn = sec.querySelector('[data-short="like"]');
      const on = want === undefined ? btn.getAttribute('aria-pressed') !== 'true' : want;
      if (on && btn.getAttribute('aria-pressed') === 'true') return;
      const r2 = await call('video.like', { id: sec.dataset.id, on });
      if (!r2.ok) { toast(r2.error); return; }
      btn.setAttribute('aria-pressed', r2.liked ? 'true' : 'false');
      btn.querySelector('[data-likes]').textContent = videoCount(r2.likes);
    }
    function burst(sec) {
      const h = sec.querySelector('.short-heart');
      h.classList.remove('go'); void h.offsetWidth; h.classList.add('go');
    }
    // The comments panel over the Short: newest first, with a box to write one.
    const commentRow = (c) => html`<div class="short-comment" data-comment="${c.id}"><a href="#/user/${c.by.userId}"><b>${c.by.username || c.by.name}</b></a>${verified(c.by.verified)}
      <span class="small muted">${ctx.ago ? ctx.ago(c.at) : ''}</span>
      ${c.canDelete ? html`<a href="#" class="small" data-short-uncomment="${c.id}" title="Delete">&times;</a>` : ''}<p>${c.text}</p></div>`;
    function drawComments(sec, v) {
      const box = sec.querySelector('.short-comments');
      box.innerHTML = html`<div class="short-comments-head"><b>${videoCount(v.comments || (v.commentList || []).length)} comments</b>
          <button type="button" class="short-x" data-short="comments" aria-label="Close comments">&times;</button></div>
        <div class="short-comments-list">${(v.commentList || []).length ? v.commentList.map(commentRow) : html`<p class="small muted">No comments yet. Say something nice!</p>`}</div>
        ${signedIn() ? html`<form class="short-comment-form" data-short-comment><input type="text" name="text" maxlength="500" placeholder="Add a comment" aria-label="Add a comment" required>
          <button class="btn small blue">Post</button></form>` : html`<p class="small muted"><a href="#/login">Log in</a> to comment.</p>`}`.s;
      sec.querySelector('[data-comments]').textContent = videoCount((v.commentList || []).length);
    }
    async function toggleComments(sec) {
      const box = sec.querySelector('.short-comments'), btn = sec.querySelector('.short-side [data-short="comments"]');
      const open = box.hidden;
      box.hidden = !open;
      btn.setAttribute('aria-expanded', open ? 'true' : 'false');
      sec.classList.toggle('talking', open);
      if (!open) { feed.focus({ preventScroll: true }); return; }
      box.innerHTML = '<p class="small muted">Loading comments...</p>';
      feed.scrollIntoView({ block: 'end', behavior: 'smooth' });   // (on a phone the panel sits at the bottom of the screen)
      const g = await call('video.get', { id: sec.dataset.id, quiet: true });
      if (!g.ok) { box.innerHTML = html`<p class="error small">${g.error}</p>`.s; return; }
      drawComments(sec, g.video);
      const input = box.querySelector('input[name="text"]');
      if (input) input.focus({ preventScroll: true });
    }
    function activate(sec) {
      if (!sec || sec.classList.contains('on')) return;
      const old = playing();
      if (old) {
        old.classList.remove('on'); const ov = old.querySelector('video'); ov.pause(); sendWatched(old.dataset.id);
        if (!old.querySelector('.short-comments').hidden) toggleComments(old);
      }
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
          const fol = sec.querySelector('[data-short="follow"]');
          if (fol) { fol.hidden = false; setFollow(fol, g.video.following); }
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
      if (el.duration > 0) {
        const pct = Math.min(100, t / el.duration * 100), bar = sec.querySelector('.short-progress');
        bar.firstElementChild.style.width = pct + '%';
        bar.setAttribute('aria-valuenow', String(Math.round(pct)));
      }
      if ((watched.get(sec.dataset.id) || 0) >= 60) sendWatched(sec.dataset.id);
    }, true);
    feed.addEventListener('click', async (e) => {
      const sec = e.target.closest('.short');
      if (!sec) return;
      const btn = e.target.closest('[data-short]');
      const el = sec.querySelector('video');
      if (e.target.closest('.short-comments') && !btn) {
        const del = e.target.closest('[data-short-uncomment]');
        if (!del) return;
        e.preventDefault();
        if (!confirm('Delete this comment?')) return;
        const r3 = await call('video.uncomment', { id: sec.dataset.id, comment: del.dataset.shortUncomment });
        if (!r3.ok) { toast(r3.error); return; }
        drawComments(sec, r3.video);
        return;
      }
      const seek = e.target.closest('.short-progress');
      if (seek) {   // tap the red line to jump
        const box = seek.getBoundingClientRect();
        if (el.duration > 0) el.currentTime = Math.max(0, Math.min(1, (e.clientX - box.left) / box.width)) * el.duration;
        el.dataset.last = '';
        return;
      }
      if (!btn) {   // a tap on the video: pause or play (a double-tap likes it instead)
        if (e.target.closest('a')) return;
        activate(sec);
        if (e.detail === 2) {
          clearTimeout(tapTimer);
          burst(sec);
          like(sec, true);
          return;
        }
        clearTimeout(tapTimer);
        tapTimer = setTimeout(() => {
          if (el.paused) { el.play().catch(() => {}); sec.classList.remove('paused'); } else { el.pause(); sec.classList.add('paused'); }
        }, 250);   // (waits a moment, so a double-tap doesn't pause it)
        return;
      }
      const id = sec.dataset.id;
      if (btn.dataset.short === 'comments') { toggleComments(sec); return; }
      if (btn.dataset.short === 'follow') {
        const want = !btn.dataset.on;
        const r4 = await call(want ? 'follow.add' : 'follow.remove', { user: btn.dataset.user });
        if (!r4.ok) { toast(r4.error); return; }
        feed.querySelectorAll('[data-short="follow"][data-user="' + CSS.escape(btn.dataset.user) + '"]').forEach((b) => setFollow(b, want));
        return;
      }
      if (btn.dataset.short === 'sound') {
        muted = !muted;
        remember(kSoundKey, !muted);
        feed.querySelectorAll('video').forEach((v) => { v.muted = muted; });
        feed.querySelectorAll('[data-sound]').forEach((s) => { s.innerHTML = muted ? '&#128263;' : '&#128266;'; });
        if (!muted && el.paused && sec.classList.contains('on')) el.play().catch(() => {});
      } else if (btn.dataset.short === 'share') {
        const link = location.origin + location.pathname + '#/shorts/' + encodeURIComponent(id);
        try { await navigator.clipboard.writeText(link); toast('Link copied!'); } catch { toast(link, 8000); }
      } else if (btn.dataset.short === 'like') {
        await like(sec);
        if (btn.getAttribute('aria-pressed') === 'true') burst(sec);
      }
    });
    let tapTimer = 0;
    // Writing a comment.
    feed.addEventListener('submit', async (e) => {
      const form = e.target.closest('[data-short-comment]');
      if (!form) return;
      e.preventDefault();
      const sec = form.closest('.short'), input = form.querySelector('input[name="text"]');
      const text = input.value.trim();
      if (!text) return;
      form.querySelector('button').disabled = true;
      const r5 = await call('video.comment', { id: sec.dataset.id, text });
      form.querySelector('button').disabled = false;
      if (!r5.ok) { toast(r5.error); return; }
      drawComments(sec, r5.video);
    });
    // Auto-next: when a Short ends, the next one starts (otherwise each one loops).
    feed.addEventListener('ended', (e) => {
      const sec = e.target.closest('.short');
      if (!autoNext || !sec || !sec.classList.contains('on')) return;
      const next = sec.nextElementSibling;
      if (next) next.scrollIntoView({ behavior: 'smooth', block: 'start' }); else e.target.play().catch(() => {});
    }, true);
    const autoBox = document.querySelector('[data-shorts-auto]');
    if (autoBox) autoBox.addEventListener('change', () => {
      autoNext = autoBox.checked;
      remember(kAutoKey, autoNext);
      feed.querySelectorAll('video').forEach((v) => { v.loop = !autoNext; });
    });
    feed.addEventListener('keydown', (e) => {
      if (e.target.closest && e.target.closest('input, textarea')) return;   // (typing a comment)
      const cur0 = playing();
      const k = e.key.length === 1 ? e.key.toLowerCase() : e.key;
      if (cur0 && (k === ' ' || k === 'k')) { e.preventDefault(); cur0.querySelector('video').click(); return; }
      if (cur0 && k === 'm') { cur0.querySelector('[data-short="sound"]').click(); return; }
      if (cur0 && k === 'l') { cur0.querySelector('[data-short="like"]').click(); return; }
      if (cur0 && k === 'c') { toggleComments(cur0); return; }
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
