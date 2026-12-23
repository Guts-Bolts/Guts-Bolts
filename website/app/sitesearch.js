// The search box at the top of every page. Type and it suggests things from all over the
// site as you go: pages (Settings, Catalog, Redeem codes...), games, catalog items, people,
// groups, videos, audio, art, forum threads and Academy courses.
//
//   - Pages are matched right here in the browser (from products.js plus the account pages
//     below), so they show from the first letter. Everything else comes from the server's
//     search.all request (worker/sitesearch.js, src/server/ServerSiteSearch.cpp) once you've
//     typed 2 letters. The server only ever sends public things you're allowed to see.
//   - Keyboard: "/" (or Ctrl+K) jumps into the box from anywhere, the arrow keys move through the
//     suggestions, Enter opens one (or the full results page if none is picked), Esc closes it.
//   - Enter with nothing picked, or "See all results", opens #/search?q=... (the search page,
//     drawn by searchPage below).
import { PRODUCTS } from './products.js';

const kWait = 140;          // ms after the last key before asking the server
const kPagesShown = 4;      // page suggestions in the box
const kMinServer = 2;       // letters before asking the server

// Pages of the site that aren't a product's own tab, with extra words people might type.
const SITE_PAGES = [
  ['Avatar', '#/avatar', 'character outfit clothes customize customise look body'],
  ['Friends', '#/friends', 'friend requests followers following'],
  ['Messages', '#/messages', 'inbox mail dm private message'],
  ['Notifications', '#/notifications', 'bell alerts'],
  ['Groups', '#/groups', 'clans communities'],
  ['Bolts', '#/bolts', 'currency money buy robux coins wallet'],
  ['Redeem codes', '#/redeem', 'promo code coupon gift card'],
  ['Trades', '#/trades', 'trade swap limited'],
  ['Settings', '#/settings', 'account password privacy email language dark mode theme keys security'],
  ['Updates', '#/updates', 'news changelog patch notes what is new'],
  ['Roadmap', '#/updates', 'plans coming soon'],
  ['Support', '#/support', 'help contact report bug'],
  ['Download Studio and the Player', '../#download', 'download install app studio player windows mac linux'],
  ['All products', '../products.html', 'products everything'],
  ['Developers and API', '../developers', 'api developers open data'],
  ['Terms of use', '#/terms', 'rules terms'],
  ['Privacy', '../privacy', 'privacy cookies data'],
  ['Staff', '#/staff', 'admin moderation', 'staff'],
];
// More words for a product's own pages.
const EXTRA_WORDS = {
  Catalog: 'shop store items hats clothes accessories buy',
  Create: 'make build develop upload studio',
  Library: 'models decals audio plugins toolbox assets',
  Live: 'stream streaming broadcast go live',
  Forum: 'forums discuss threads posts',
  Leaderboards: 'top best ranking',
};

// Every page the box can suggest: [{title, href, words, product, staff}] (exported for tests).
export function pageIndex(products = PRODUCTS) {
  const out = [], seen = new Set();
  const add = (title, href, words, product, staff) => {
    const key = title.toLowerCase() + '|' + href;
    if (seen.has(key)) return;
    seen.add(key);
    out.push({ title, href, words: words || '', product: product || '', staff: !!staff });
  };
  for (const p of products) {
    if (p.status !== 'open') continue;
    add(p.name, p.href, (p.blurb || '') + ' ' + (EXTRA_WORDS[p.name] || ''), p.name);
    for (const [label, href] of p.links || []) add(label, href, EXTRA_WORDS[label] || '', p.name);
  }
  for (const [title, href, words, staff] of SITE_PAGES) add(title, href, words, '', staff === 'staff');
  return out;
}

// (Like worker/sitesearch.js searchScore, so pages and server results rank alike.)
export function score(name, extra, q) {
  const words = String(q || '').toLowerCase().replace(/\s+/g, ' ').trim().split(' ').filter(Boolean);
  if (!words.length) return 0;
  const n = String(name || '').toLowerCase(), x = String(extra || '').toLowerCase(), whole = words.join(' ');
  for (const w of words) if (!n.includes(w) && !x.includes(w)) return 0;
  if (n === whole) return 100;
  if (n.startsWith(whole)) return 70;
  if ((' ' + n).includes(' ' + whole)) return 50;
  if (n.includes(whole)) return 30;
  if (words.every((w) => n.includes(w))) return 25;
  return 10;
}

// The best pages for a search (staff pages only for staff).
export function matchPages(index, q, most = kPagesShown, staff = false) {
  return index.filter((p) => staff || !p.staff)
    .map((p) => [score(p.title, p.words + ' ' + p.product, q), p])
    .filter(([s]) => s > 0)
    .sort((a, b) => b[0] - a[0] || a[1].title.length - b[1].title.length)
    .slice(0, most)
    .map(([, p]) => ({ id: p.href, title: p.title, sub: p.product ? p.product + ' page' : 'Page', href: p.href, pic: '' }));
}

const esc = (s) => String(s == null ? '' : s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const t = (s) => s;   // (the page's words are translated after they're drawn, like everywhere else)
const ICONS = { pages: '#', games: 'G', items: 'C', people: '@', groups: 'G', videos: 'V', audio: 'A', art: 'A', forum: 'F', courses: 'L' };

// One suggestion's row.
function row(x, kind, id) {
  const pic = x.pic ? `<img src="${esc(x.pic)}" alt="" loading="lazy" onerror="this.remove()">` : '';
  return `<a class="ts-opt" role="option" id="${id}" href="${esc(x.href)}" data-kind="${kind}" aria-selected="false" tabindex="-1">` +
    `<span class="ts-pic ts-k-${kind}" aria-hidden="true">${pic}<b>${esc(ICONS[kind] || '?')}</b></span>` +
    `<span class="ts-txt"><span class="ts-title">${esc(x.title)}</span><span class="ts-sub">${esc(x.sub || '')}</span></span></a>`;
}

// The whole box's list: pages first, then the server's groups. Exported for tests.
export function listHtml(q, pages, groups, waiting) {
  let n = 0, out = '';
  const section = (label, kind, items) => {
    if (!items.length) return;
    out += `<div class="ts-group" role="group" aria-label="${esc(t(label))}"><div class="ts-head">${esc(t(label))}</div>`;
    for (const x of items) out += row(x, kind, 'ts-opt-' + n++);
    out += '</div>';
  };
  section('Pages', 'pages', pages);
  for (const g of groups || []) section(g.label, g.kind, g.results || []);
  if (waiting && !n) out += `<div class="ts-note">${esc(t('Searching...'))}</div>`;
  else if (!waiting && !n) out += `<div class="ts-note">${esc(t('Nothing found for'))} "${esc(q)}"</div>`;
  out += `<a class="ts-opt ts-all" role="option" id="ts-opt-${n}" href="#/search?q=${encodeURIComponent(q)}" aria-selected="false" tabindex="-1">` +
    `<span class="ts-pic ts-k-all" aria-hidden="true"><b>&#8594;</b></span><span class="ts-txt"><span class="ts-title">${esc(t('See all results for'))} "${esc(q)}"</span></span></a>`;
  return out;
}

// Hook the box up. call(op, args): the site's server call. isStaff(): show staff pages?
export function setupSiteSearch({ call, isStaff = () => false }) {
  const form = document.querySelector('.topsearch');
  if (!form || form.dataset.ready) return;
  form.dataset.ready = '1';
  const input = form.querySelector('input[name=q]');
  const list = form.querySelector('.ts-list');
  const index = pageIndex();
  const cache = new Map();
  let timer = 0, asked = '', active = -1, lastQ = '';

  const opts = () => [...list.querySelectorAll('.ts-opt')];
  const open = (on) => {
    list.hidden = !on;
    input.setAttribute('aria-expanded', on ? 'true' : 'false');
    form.classList.toggle('ts-open', on);
    document.documentElement.classList.toggle('ts-searching', on);
    if (!on) { active = -1; input.removeAttribute('aria-activedescendant'); }
  };
  const pick = (i) => {
    const all = opts();
    if (!all.length) return;
    active = (i + all.length) % all.length;
    all.forEach((o, k) => o.setAttribute('aria-selected', k === active ? 'true' : 'false'));
    input.setAttribute('aria-activedescendant', all[active].id);
    all[active].scrollIntoView({ block: 'nearest' });
  };
  const draw = (q) => {
    const pages = matchPages(index, q, kPagesShown, isStaff());
    const got = cache.get(q.toLowerCase());
    const waiting = q.length >= kMinServer && !got;
    list.innerHTML = listHtml(q, pages, got || [], waiting);
    active = -1;
    input.removeAttribute('aria-activedescendant');
    open(true);
  };
  const ask = async (q) => {
    const key = q.toLowerCase();
    if (cache.has(key) || q.length < kMinServer) return;
    asked = key;
    let groups = [];
    try {
      const r = await call('search.all', { q, each: 4 });
      groups = r && r.ok ? r.groups : [];
    } catch { groups = []; }
    cache.set(key, groups);
    if (cache.size > 60) cache.delete(cache.keys().next().value);
    if (asked === key && input.value.trim().toLowerCase() === key && document.activeElement === input) draw(input.value.trim());
  };
  const changed = () => {
    const q = input.value.trim();
    if (q === lastQ && !list.hidden) return;
    lastQ = q;
    clearTimeout(timer);
    if (!q) { open(false); return; }
    draw(q);
    if (q.length >= kMinServer && !cache.has(q.toLowerCase())) timer = setTimeout(() => ask(q), kWait);
  };
  const go = (href) => {
    open(false);
    input.blur();
    if (href.startsWith('#')) location.hash = href.slice(1); else location.href = href;
  };

  input.setAttribute('role', 'combobox');
  input.setAttribute('aria-autocomplete', 'list');
  input.setAttribute('aria-expanded', 'false');
  input.setAttribute('aria-controls', list.id);
  input.addEventListener('input', changed);
  input.addEventListener('focus', () => { if (input.value.trim()) { lastQ = ''; changed(); } });
  input.addEventListener('keydown', (e) => {
    if (e.key === 'ArrowDown') { e.preventDefault(); if (list.hidden) changed(); pick(active + 1); }
    else if (e.key === 'ArrowUp') { e.preventDefault(); pick(active - 1); }
    else if (e.key === 'Escape') {
      if (!list.hidden) { e.preventDefault(); open(false); } else if (input.value) { e.preventDefault(); input.value = ''; lastQ = ''; } else input.blur();
    } else if (e.key === 'Enter') {
      e.preventDefault();
      const all = opts();
      const q = input.value.trim();
      if (active >= 0 && all[active]) go(all[active].getAttribute('href'));
      else if (q) go('#/search?q=' + encodeURIComponent(q));
    } else if (e.key === 'Tab') open(false);
  });
  form.addEventListener('submit', (e) => {
    e.preventDefault();
    e.stopPropagation();
    const q = input.value.trim();
    if (q) go('#/search?q=' + encodeURIComponent(q));
  }, true);
  list.addEventListener('mousedown', (e) => e.preventDefault());   // (so the box keeps focus)
  list.addEventListener('click', (e) => {
    const a = e.target.closest('.ts-opt');
    if (!a) return;
    e.preventDefault();
    go(a.getAttribute('href'));
  });
  list.addEventListener('mousemove', (e) => {
    const a = e.target.closest('.ts-opt');
    if (a) { const i = opts().indexOf(a); if (i !== active) pick(i); }
  });
  input.addEventListener('blur', () => setTimeout(() => { if (document.activeElement !== input) open(false); }, 120));
  document.addEventListener('keydown', (e) => {
    const el = document.activeElement;
    const typing = el && (el.isContentEditable || /^(INPUT|TEXTAREA|SELECT)$/.test(el.tagName));
    if ((e.key === '/' && !typing && !e.ctrlKey && !e.metaKey && !e.altKey) || ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'k')) {
      e.preventDefault();
      input.focus();
      input.select();
    }
  });
  window.addEventListener('hashchange', () => open(false));
}

// The full results page (#/search?q=...): every kind, up to 10 of each.
export async function searchPage({ show, pageCall, isStaff = () => false }) {
  const q = (new URLSearchParams((location.hash.split('?')[1] || '')).get('q') || '').trim();
  const input = document.querySelector('.topsearch input[name=q]');
  if (input && document.activeElement !== input) input.value = q;
  if (!q) { show({ s: `<h1>${esc(t('Search'))}</h1><p class="muted">${esc(t('Type in the search box at the top of the page.'))}</p>` }); return; }
  const pages = matchPages(pageIndex(), q, 8, isStaff());
  let groups = [];
  if (q.length >= kMinServer) {
    const r = await pageCall('search.all', { q, each: 10 });
    groups = r && r.ok ? r.groups : [];
  }
  const block = (label, kind, items, total) => items.length ? `<section class="box sr-group"><h2>${esc(t(label))}` +
    `${total > items.length ? ` <span class="small muted">(${items.length} of ${total})</span>` : ''}</h2>` +
    `<div class="sr-list">${items.map((x, i) => row(x, kind, 'sr-' + kind + '-' + i).replace('role="option"', '').replace(' tabindex="-1"', '')).join('')}</div></section>` : '';
  const body = block('Pages', 'pages', pages, pages.length) + groups.map((g) => block(g.label, g.kind, g.results, g.total)).join('');
  show({ s: `<h1>${esc(t('Search results for'))} "${esc(q)}"</h1>` +
    (body || `<p class="muted">${esc(t('Nothing found. Try fewer or different words.'))}</p>`) +
    `<p class="small muted">${esc(t('Tip: press / anywhere to jump into the search box.'))}</p>` });
}
