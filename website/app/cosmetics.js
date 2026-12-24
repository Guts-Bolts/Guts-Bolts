// Profile rewards on the website (worker/cosmetics.js has the rules: you earn them on the Assembly
// Line, they can't be bought or traded). This file draws them; all the art is our own, made of CSS
// gradients, so there are no pictures to load.
//   cosmeticChip(c)                          a small preview and the name, for the Assembly Line
//   applyProfileBackground(view, bg)         a profile page: put its Showcase background behind it
//   applyAvatarDecoration(box, deco)         a profile page: put its avatar decoration around the avatar
//   emojiFace(e)                             a reaction as HTML: an earned emoji's picture, or the normal emoji
//   reactionChoices(base)                    the reactions you can add: the normal ones, then your earned emojis
//   setMyEmojis(ids)                         app.js tells this file which emojis you earned (meJson's `emojis`)
//   mountCosmeticsPicker(box, call, toast, view)   your own profile: pick which ones to show
//   galleryHtml({avatar, smallAvatar, where})  every reward at once, for the gallery page (#/line/rewards)
//   mountGallery(box)                        puts the gallery's backgrounds and decorations on (after galleryHtml)

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const okId = (id) => /^[a-z0-9-]{1,40}$/.test(String(id || ''));

// Showcase backgrounds: the whole profile page's backdrop. Each one also has `ink`, the colour of
// text drawn straight on it ('#fff' or '#111').
export const BACKGROUNDS = {
  'bg-blueprint': { ink: '#fff', css: 'background-color:#1d4f91;background-image:linear-gradient(rgba(255,255,255,.16) 1px,transparent 1px),' +
    'linear-gradient(90deg,rgba(255,255,255,.16) 1px,transparent 1px),linear-gradient(rgba(255,255,255,.07) 1px,transparent 1px),' +
    'linear-gradient(90deg,rgba(255,255,255,.07) 1px,transparent 1px);background-size:100px 100px,100px 100px,20px 20px,20px 20px' },
  'bg-foundry': { ink: '#fff', css: 'background:radial-gradient(ellipse at 50% 115%,#ffb347 0%,#ff7a18 14%,#b3261e 34%,#3a1108 66%,#140604 100%)' },
  'bg-night-shift': { ink: '#fff', css: 'background:radial-gradient(#ffd27a 1px,transparent 1.6px) 0 0/46px 46px,' +
    'radial-gradient(#7ad1ff 1px,transparent 1.6px) 23px 17px/71px 71px,linear-gradient(180deg,#0b1026,#1b1446 70%,#2a1650)' },
  'bg-hazard-bay': { ink: '#fff', css: 'background:linear-gradient(180deg,transparent 0 44px,#2b2e33 44px calc(100% - 44px),transparent calc(100% - 44px)),' +
    'repeating-linear-gradient(-45deg,#f2c200 0 22px,#1a1a1a 22px 44px)' },
  'bg-circuit': { ink: '#fff', css: 'background:radial-gradient(circle,#d4b45a 3px,transparent 4px) 0 0/80px 80px,' +
    'linear-gradient(90deg,transparent calc(50% - 1px),rgba(170,255,170,.28) calc(50% - 1px) calc(50% + 1px),transparent calc(50% + 1px)) 40px 0/80px 80px,' +
    'linear-gradient(transparent calc(50% - 1px),rgba(170,255,170,.28) calc(50% - 1px) calc(50% + 1px),transparent calc(50% + 1px)) 0 40px/80px 80px,#0f4d2c' },
  'bg-chrome': { ink: '#111', css: 'background:repeating-linear-gradient(90deg,rgba(255,255,255,.07) 0 2px,rgba(0,0,0,.04) 2px 4px),' +
    'linear-gradient(160deg,#eef1f4,#9aa3ad 42%,#e3e7ec 58%,#7b848e)' },
  'bg-overclocked': { ink: '#fff', css: 'background:radial-gradient(circle at 18% 22%,rgba(255,79,216,.85),transparent 38%),' +
    'radial-gradient(circle at 82% 72%,rgba(91,108,255,.9),transparent 44%),linear-gradient(135deg,#1b0638,#3a0b5c)' },
  'bg-rust-belt': { ink: '#fff', css: 'background:radial-gradient(circle at 28% 38%,rgba(0,0,0,.28),transparent 30%),' +
    'radial-gradient(circle at 74% 66%,rgba(255,180,90,.28),transparent 36%),linear-gradient(135deg,#7a3416,#b5562a 50%,#5b2410)' },
};

// Avatar decorations: a frame around your avatar. `css` styles the frame (the avatar's own box,
// .cos-deco-<id>), `corner` is an optional mark drawn on its top-left and bottom-right corners.
export const DECORATIONS = {
  'deco-gear-ring': { css: 'border:6px dashed #8b939c;border-radius:50%;box-shadow:0 0 0 4px #5b636c,inset 0 0 0 4px #5b636c' },
  'deco-hazard-tape': { css: 'border:8px solid transparent;border-image:repeating-linear-gradient(-45deg,#f2c200 0 10px,#1a1a1a 10px 20px) 8' },
  'deco-gold-rivets': { css: 'border:7px solid #c9a227;border-radius:10px;box-shadow:inset 0 0 0 2px #8a6d12,0 0 0 2px #8a6d12;' +
    'background:radial-gradient(circle,#ffe58a 2px,transparent 2.5px) 0 0/20px 20px' },
  'deco-neon-tube': { css: 'border:3px solid #7df9ff;border-radius:14px;box-shadow:0 0 8px #7df9ff,0 0 18px #19c3ff,inset 0 0 10px rgba(125,249,255,.6)' },
  'deco-circuit-trace': { css: 'border:4px solid #1f8a4c;border-radius:6px;box-shadow:0 0 0 2px #0f4d2c,inset 0 0 0 2px #7dffb0', corner: '#d4b45a' },
  'deco-spark-burst': { css: 'border:4px solid #ff8a1f;border-radius:16px;box-shadow:0 0 14px rgba(255,138,31,.75),0 0 0 2px #7a2d00', corner: '#ffd27a' },
};
// Emojis: little pictures (SVG, 32 x 32) to react with on forum posts, chats and group channels.
const E = (body) => '<svg viewBox="0 0 32 32" aria-hidden="true">' + body + '</svg>';
const BOT = (face) => E('<path d="M16 3v4" stroke="#7b848e" stroke-width="2"/><circle cx="16" cy="3" r="2" fill="#ff5a5a"/>' +
  '<rect x="4" y="7" width="24" height="21" rx="6" fill="#aeb7c1" stroke="#5b636c" stroke-width="1.5"/><rect x="1.5" y="14" width="3" height="7" rx="1.5" fill="#7b848e"/>' +
  '<rect x="27.5" y="14" width="3" height="7" rx="1.5" fill="#7b848e"/>' + face);
export const EMOJIS = {
  'emo-bolt': E('<path d="M18 2 6 18h8l-2 12 12-17h-8z" fill="#ffd21f" stroke="#a37b00" stroke-width="1.5" stroke-linejoin="round"/>'),
  'emo-gear': E('<g fill="#9aa3ad" stroke="#5b636c" stroke-width="1">' + [0, 45, 90, 135].map((a) => '<rect x="13" y="1.5" width="6" height="29" rx="1.5" transform="rotate(' + a + ' 16 16)"/>').join('') +
    '<circle cx="16" cy="16" r="10"/></g><circle cx="16" cy="16" r="4" fill="#5b636c"/>'),
  'emo-wrench': E('<g transform="rotate(45 16 16)"><rect x="13.5" y="11" width="5" height="19" rx="2.5" fill="#8b939c" stroke="#4d545b"/>' +
    '<path d="M9 9a7 7 0 1 1 14 0l-3.5 3h-7z" fill="#aeb7c1" stroke="#4d545b"/><rect x="13.5" y="1" width="5" height="7" fill="#fff" opacity=".9"/></g>'),
  'emo-hex-nut': E('<path d="M16 2 28 9v14l-12 7-12-7V9z" fill="#c9a227" stroke="#7d6311" stroke-width="1.5"/><circle cx="16" cy="16" r="6" fill="#7d6311"/><circle cx="16" cy="16" r="4" fill="#f4e3a0"/>'),
  'emo-spark': E('<path d="M16 1 19 13 31 16 19 19 16 31 13 19 1 16 13 13z" fill="#ffb21f" stroke="#c25e00" stroke-linejoin="round"/><circle cx="16" cy="16" r="3" fill="#fff6c7"/>'),
  'emo-bot-grin': BOT('<circle cx="11" cy="15" r="2.5" fill="#1f2a36"/><circle cx="21" cy="15" r="2.5" fill="#1f2a36"/><path d="M9 20q7 6 14 0z" fill="#1f2a36"/><path d="M11 20.6h10" stroke="#fff" stroke-width="1.2"/>'),
  'emo-bot-wow': BOT('<circle cx="11" cy="14.5" r="3.5" fill="#fff" stroke="#1f2a36" stroke-width="1.5"/><circle cx="21" cy="14.5" r="3.5" fill="#fff" stroke="#1f2a36" stroke-width="1.5"/>' +
    '<circle cx="11" cy="14.5" r="1.3" fill="#1f2a36"/><circle cx="21" cy="14.5" r="1.3" fill="#1f2a36"/><ellipse cx="16" cy="22.5" rx="3" ry="3.5" fill="#1f2a36"/>'),
  'emo-bot-sad': BOT('<path d="M8.5 15.5q2.5-2 5 0M18.5 15.5q2.5-2 5 0" stroke="#1f2a36" stroke-width="1.8" fill="none"/><path d="M11 24q5-4 10 0" stroke="#1f2a36" stroke-width="1.8" fill="none"/>' +
    '<path d="M22 17q2 3.5 0 5.5-2-2 0-5.5z" fill="#b5562a"/>'),
  'emo-hammer': E('<rect x="14" y="11" width="4.5" height="19" rx="2" fill="#b07a45" stroke="#6b4521"/><rect x="5" y="4" width="22" height="8" rx="2" fill="#8b939c" stroke="#4d545b" stroke-width="1.5"/>' +
    '<rect x="7" y="5.5" width="18" height="2" fill="#fff" opacity=".5"/>'),
  'emo-magnet': E('<path d="M5 4h8v12a3 3 0 0 0 6 0V4h8v12a11 11 0 0 1-22 0z" fill="#e23b3b" stroke="#8a1c1c" stroke-width="1.5"/><rect x="5" y="4" width="8" height="5" fill="#d7dde3"/><rect x="19" y="4" width="8" height="5" fill="#d7dde3"/>'),
  'emo-battery': E('<rect x="3" y="8" width="23" height="16" rx="3" fill="#2b2e33" stroke="#111" stroke-width="1.5"/><rect x="26" y="12.5" width="3.5" height="7" rx="1" fill="#2b2e33"/>' +
    '<rect x="6" y="11" width="5" height="10" rx="1" fill="#3ddc6b"/><rect x="12.5" y="11" width="5" height="10" rx="1" fill="#3ddc6b"/><rect x="19" y="11" width="4.5" height="10" rx="1" fill="#3ddc6b"/>'),
  'emo-oil-heart': E('<path d="M16 28C5 20 2 14 2 9.5A6.5 6.5 0 0 1 16 7a6.5 6.5 0 0 1 14 2.5C30 14 27 20 16 28z" fill="#2a2440" stroke="#110d1f" stroke-width="1.5"/>' +
    '<path d="M8 8.5q2-2.5 5-1" stroke="#b9a7ff" stroke-width="2" fill="none" stroke-linecap="round"/><circle cx="21" cy="11" r="1.5" fill="#7ad1ff"/>'),
};
export const EMOJI_NAMES = { 'emo-bolt': 'Bolt', 'emo-gear': 'Gear', 'emo-wrench': 'Wrench', 'emo-hex-nut': 'Hex Nut', 'emo-spark': 'Spark',
  'emo-bot-grin': 'Grinning Bot', 'emo-bot-wow': 'Shocked Bot', 'emo-bot-sad': 'Rusty Tear', 'emo-hammer': 'Hammer', 'emo-magnet': 'Magnet',
  'emo-battery': 'Full Charge', 'emo-oil-heart': 'Oil Heart' };
// Every reward's name, the same as COSMETICS in worker/cosmetics.js (a test checks they match).
export const NAMES = { 'bg-blueprint': 'Blueprint Grid', 'bg-foundry': 'Foundry Glow', 'bg-night-shift': 'Night Shift', 'bg-hazard-bay': 'Hazard Bay',
  'bg-circuit': 'Circuit Board', 'bg-chrome': 'Brushed Chrome', 'bg-overclocked': 'Overclocked Surge', 'bg-rust-belt': 'Rust Belt',
  'deco-gear-ring': 'Gear Ring', 'deco-hazard-tape': 'Hazard Tape', 'deco-gold-rivets': 'Gold Rivets', 'deco-neon-tube': 'Neon Tube',
  'deco-circuit-trace': 'Circuit Trace', 'deco-spark-burst': 'Spark Burst', ...EMOJI_NAMES };
export const EMOJI_KEYS = Object.keys(EMOJIS);   // in the servers' order (EMOJI_IDS in worker/cosmetics.js)
// A reaction as HTML: an earned emoji's picture, or the normal emoji as text.
export const emojiFace = (e) => EMOJIS[e] ? '<span class="cos-emoji" title="' + esc(EMOJI_NAMES[e]) + '">' + EMOJIS[e] + '</span>' : esc(e);
// A reaction's name for a tooltip.
export const emojiName = (e) => EMOJI_NAMES[e] || String(e ?? '');
let myEmojis = [];
export function setMyEmojis(ids) { myEmojis = Array.isArray(ids) ? ids.filter((id) => EMOJIS[id]) : []; }
export const reactionChoices = (base) => [...base, ...myEmojis];

const ART = (id) => BACKGROUNDS[id] ? 'bg' : DECORATIONS[id] ? 'deco' : '';
export const KIND_LABEL = { background: 'Showcase background', decoration: 'Avatar decoration', emoji: 'Emoji' };

// A little preview of a reward and its name ('' for one this website doesn't know yet).
export function cosmeticChip(c, extra = '') {
  if (!c || !okId(c.id)) return '';
  const art = ART(c.id);
  const swatch = EMOJIS[c.id] ? '<span class="cos-emoji" aria-hidden="true">' + EMOJIS[c.id] + '</span> '
    : '<i class="cos-swatch' + (art ? ' cos-' + art + '-' + c.id : '') + '" aria-hidden="true"></i>';
  return '<span class="cos-chip' + (c.owned ? ' cos-owned' : '') + '" title="' + esc((KIND_LABEL[c.kind] || 'Profile reward') + ': ' + c.name + (c.owned ? ' (you have it)' : '')) + '">' +
    swatch + esc(c.name) + extra + '</span>';
}

// Puts an avatar decoration around the avatar (the box that holds it, like #profileAvatar).
export function applyAvatarDecoration(box, deco) {
  if (!box) return;
  for (const k of [...box.classList]) if (k.startsWith('cos-deco')) box.classList.remove(k);
  if (deco && DECORATIONS[deco.id]) box.classList.add('cos-deco', 'cos-deco-' + deco.id);
  box.title = deco && DECORATIONS[deco.id] ? 'Avatar decoration: ' + deco.name : '';
}

// Puts the profile (its name row and both columns) on its Showcase background.
export function applyProfileBackground(view, bg) {
  if (!view) return;
  const old = view.querySelector('.cos-page');
  if (old) { while (old.firstChild) old.parentNode.insertBefore(old.firstChild, old); old.remove(); }
  if (!bg || !BACKGROUNDS[bg.id]) return;
  const head = view.querySelector('.profile-head'), body = view.querySelector('.profile');
  if (!head || !body || head.parentNode !== body.parentNode) return;
  const page = document.createElement('div');
  page.className = 'cos-page cos-bg-' + bg.id;
  page.style.setProperty('--cos-ink', BACKGROUNDS[bg.id].ink);
  head.parentNode.insertBefore(page, head);
  let n = head;
  while (n) { const next = n.nextSibling; page.appendChild(n); if (n === body) break; n = next; }
  const label = document.createElement('div');
  label.className = 'cos-page-label small';
  label.textContent = 'Showcase background: ' + bg.name;
  page.appendChild(label);
}

// The gallery (#/line/rewards): every Showcase background, avatar decoration and emoji, drawn the
// same way a profile draws them. `avatar` / `smallAvatar` are HTML for a sample avatar, and `where`
// says which stations give each one this month ({id: ['Main Line, station 30']}, from line.get).
export function galleryHtml({ avatar = '', smallAvatar = '', where = {} } = {}) {
  const when = (id) => '<span class="cosg-where small' + ((where[id] || []).length ? '' : ' muted') + '">' +
    ((where[id] || []).length ? 'This month: ' + esc(where[id].join(' and ')) : 'Not on this month\'s line') + '</span>';
  const bgs = Object.keys(BACKGROUNDS).map((id) => '<figure class="cosg-bg" data-cosg-bg="' + id + '">' +
    '<div class="profile-head"><span class="cosg-av" aria-hidden="true">' + smallAvatar + '</span><b>Your name</b></div>' +
    '<div class="profile"><div class="box cosg-fake"><i></i><i></i></div><div class="box cosg-fake"><i></i><i></i><i></i></div></div>' +
    '<figcaption><b>' + esc(NAMES[id]) + '</b>' + when(id) + '</figcaption></figure>').join('');
  const decos = Object.keys(DECORATIONS).map((id) => '<figure class="cosg-deco"><div class="cosg-stage"><div class="cosg-frame" data-cosg-deco="' + id + '">' + avatar + '</div></div>' +
    '<figcaption><b>' + esc(NAMES[id]) + '</b>' + when(id) + '</figcaption></figure>').join('');
  const emojis = EMOJI_KEYS.map((id) => '<figure class="cosg-emo"><span class="cos-emoji big" aria-hidden="true">' + EMOJIS[id] + '</span>' +
    '<figcaption><b>' + esc(NAMES[id]) + '</b>' + when(id) + '</figcaption></figure>').join('');
  const sample = '<div class="cosg-post box"><p class="small"><b>Your name</b> &middot; how they look as reactions on a forum post</p><div class="fx-reacts">' +
    ['👍', 'emo-bolt', 'emo-bot-grin', 'emo-gear', 'emo-oil-heart', 'emo-spark'].map((e, i) => '<span class="fx-react' + (i === 1 ? ' mine' : '') + '" title="' + esc(emojiName(e)) + '">' +
      emojiFace(e) + '<span>' + [12, 7, 5, 3, 2, 1][i] + '</span></span>').join('') + '</div></div>';
  const part = (title, n, what, body) => '<section class="box cosg-part"><h2 class="boxhead">' + title + ' (' + n + ')</h2><p class="small muted">' + what + '</p>' + body + '</section>';
  return part('Showcase backgrounds', Object.keys(BACKGROUNDS).length, 'A backdrop behind your whole profile page.', '<div class="cosg-bgs">' + bgs + '</div>') +
    part('Avatar decorations', Object.keys(DECORATIONS).length, 'A frame around your avatar on your profile.', '<div class="cosg-decos">' + decos + '</div>') +
    part('Emojis', EMOJI_KEYS.length, 'React with them on forum posts, chats and group channels. Everyone sees them.', '<div class="cosg-emos">' + emojis + '</div>' + sample);
}
// Puts each background and decoration on in the gallery, with the same code a profile uses.
export function mountGallery(box) {
  if (!box) return;
  for (const f of box.querySelectorAll('[data-cosg-bg]')) applyProfileBackground(f, { id: f.dataset.cosgBg, name: NAMES[f.dataset.cosgBg] });
  for (const f of box.querySelectorAll('[data-cosg-deco]')) applyAvatarDecoration(f, { id: f.dataset.cosgDeco, name: NAMES[f.dataset.cosgDeco] });
}

// Your own profile: the rewards you've earned, and which ones show.
export function mountCosmeticsPicker(box, call, toast, view) {
  if (!box) return;
  const kinds = [['background', BACKGROUNDS, 'bg', 'Showcase backgrounds', 'Put one behind your whole profile.'],
    ['decoration', DECORATIONS, 'deco', 'Avatar decorations', 'Put a frame around your avatar.']];
  const draw = (r) => {
    const sections = kinds.map(([kind, art, cls, title, what]) => {
      const mine = (r.owned || []).filter((c) => c.kind === kind && art[c.id]);
      if (!mine.length) return '';
      const on = r.equipped && r.equipped[kind] ? r.equipped[kind].id : '';
      const opt = (id, name, swatch) => '<button type="button" class="cos-opt' + (id === on ? ' on' : '') + '" data-kind="' + kind + '" data-cos="' + esc(id) + '" aria-pressed="' + (id === on) + '">' +
        swatch + '<span class="small">' + esc(name) + '</span></button>';
      return '<h3 class="cos-kind small">' + title + '</h3><p class="small muted">' + what + '</p><div class="cos-pick">' +
        mine.map((c) => opt(c.id, c.name, '<i class="cos-swatch big cos-' + cls + '-' + esc(c.id) + '" aria-hidden="true"></i>')).join('') +
        opt('', 'None', '<i class="cos-swatch big cos-none" aria-hidden="true"></i>') + '</div>';
    }).join('');
    const emojis = (r.owned || []).filter((c) => c.kind === 'emoji' && EMOJIS[c.id]);
    const emojiRow = emojis.length ? '<h3 class="cos-kind small">Emojis</h3><p class="small muted">React with these on forum posts, chats and group channels. ' +
      'Everyone sees them.</p><div class="cos-emojis">' + emojis.map((c) => '<span class="cos-emoji big" title="' + esc(c.name) + '">' + EMOJIS[c.id] + '</span>').join('') + '</div>' : '';
    box.innerHTML = '<div class="box cos-box"><h2 class="boxhead">Profile rewards</h2>' + ((sections + emojiRow) ||
      '<p class="small muted">Reach the right stations on the <a href="#/line">Assembly Line</a> to earn Showcase backgrounds, avatar decorations and emojis. New ones come out every month.</p>') +
      '</div>';
    for (const b of box.querySelectorAll('[data-cos]')) b.addEventListener('click', async () => {
      b.disabled = true;
      const kind = b.dataset.kind, e = await call('cosmetics.equip', { kind, id: b.dataset.cos });
      if (!e.ok) { toast(e.error); b.disabled = false; return; }
      const now = e.equipped[kind];
      if (kind === 'background') applyProfileBackground(view, now);
      else applyAvatarDecoration(view && view.querySelector('#profileAvatar'), now);
      toast(now ? 'Showing ' + now.name + '.' : KIND_LABEL[kind] + ' taken off.');
      draw(Object.assign({}, r, { equipped: e.equipped }));
    });
  };
  call('cosmetics.get', {}).then((r) => { if (r && r.ok) draw(r); });
}

if (typeof document !== 'undefined' && !document.getElementById('cos-style')) {
  const st = document.createElement('style');
  st.id = 'cos-style';
  st.textContent = Object.entries(BACKGROUNDS).map(([id, b]) => '.cos-bg-' + id + '{' + b.css + '}').join('') +
    Object.entries(DECORATIONS).map(([id, d]) => '.cos-deco-' + id + '{' + d.css + '}' + (d.corner ? '.cos-deco-' + id + '::before,.cos-deco-' + id + '::after{content:"";position:absolute;' +
      'width:10px;height:10px;border-radius:50%;background:' + d.corner + ';box-shadow:0 0 6px ' + d.corner + '}.cos-deco-' + id + '::before{top:-7px;left:-7px}.cos-deco-' + id + '::after{bottom:-7px;right:-7px}' : '')).join('') +
    '.cos-deco{position:relative;display:inline-block;vertical-align:top;box-sizing:border-box;padding:4px}' +
    '.cos-swatch[class*="cos-deco-"]{background:var(--panel);border-width:3px;padding:0;box-shadow:none}.cos-swatch[class*="cos-deco-"]::before,.cos-swatch[class*="cos-deco-"]::after{display:none}' +
    '.cos-swatch.big[class*="cos-deco-"]{width:46px;margin:0 auto 4px}.cos-kind{margin:8px 0 2px}' +
    '.cos-emoji{display:inline-block;width:1.25em;height:1.25em;vertical-align:-.25em;line-height:0}.cos-emoji svg{width:100%;height:100%}' +
    '.cos-emoji.big{width:34px;height:34px}.cos-emojis{display:flex;flex-wrap:wrap;gap:6px}' +
    '.cos-page{position:relative;padding:14px 14px 30px;border-radius:12px;margin:0 0 12px;box-shadow:inset 0 0 0 1px rgba(0,0,0,.25)}' +
    '.cos-page .profile-head{background:var(--panel);border-radius:8px;padding:6px 10px;margin-bottom:12px}' +
    '.cos-page .past-names{color:var(--cos-ink);text-shadow:0 1px 2px rgba(0,0,0,.4)}' +
    '.cos-page-label{position:absolute;right:14px;bottom:8px;color:var(--cos-ink);opacity:.85}' +
    '.cos-swatch{display:inline-block;width:18px;height:12px;border-radius:3px;vertical-align:-1px;margin-right:5px;box-shadow:inset 0 0 0 1px rgba(0,0,0,.3);background:#777}' +
    '.cos-swatch.big{display:block;width:100%;height:46px;margin:0 0 4px;background-size:auto}' +
    '.cos-none{background:repeating-linear-gradient(45deg,var(--panel) 0 6px,rgba(127,127,127,.25) 6px 12px)}' +
    '.cos-chip{display:inline-flex;align-items:center;font-size:.9em;white-space:nowrap}.cos-chip.cos-owned{opacity:.7}' +
    '.cos-pick{display:grid;grid-template-columns:repeat(auto-fill,minmax(88px,1fr));gap:8px}' +
    '.cos-opt{background:none;border:2px solid transparent;border-radius:8px;padding:4px;cursor:pointer;color:inherit;text-align:center}' +
    '.cos-opt.on{border-color:var(--accent,#3b82f6)}.cos-opt:focus-visible{outline:2px solid var(--accent,#3b82f6)}';
  document.head.appendChild(st);
}
