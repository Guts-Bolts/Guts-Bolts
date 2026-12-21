// Profile rewards on the website (worker/cosmetics.js has the rules: you earn them on the Assembly
// Line, they can't be bought or traded). This file draws them; all the art is our own, made of CSS
// gradients, so there are no pictures to load.
//   cosmeticChip(c)                          a small preview and the name, for the Assembly Line
//   applyProfileBackground(view, bg)         a profile page: put its Showcase background behind it
//   mountCosmeticsPicker(box, call, toast, view)   your own profile: pick which ones to show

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

// A little preview of a reward and its name ('' for one this website doesn't know yet).
export function cosmeticChip(c, extra = '') {
  if (!c || !okId(c.id)) return '';
  const swatch = BACKGROUNDS[c.id] ? '<i class="cos-swatch cos-bg-' + c.id + '" aria-hidden="true"></i>' : '<i class="cos-swatch" aria-hidden="true"></i>';
  return '<span class="cos-chip' + (c.owned ? ' cos-owned' : '') + '" title="' + esc('Showcase background: ' + c.name + (c.owned ? ' (you have it)' : '')) + '">' +
    swatch + esc(c.name) + extra + '</span>';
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

// Your own profile: the rewards you've earned, and which one shows.
export function mountCosmeticsPicker(box, call, toast, view) {
  if (!box) return;
  const draw = (r) => {
    const bgs = (r.owned || []).filter((c) => c.kind === 'background' && BACKGROUNDS[c.id]);
    const on = r.equipped && r.equipped.background ? r.equipped.background.id : '';
    box.innerHTML = '<div class="box cos-box"><h2 class="boxhead">Profile rewards</h2>' +
      (bgs.length ? '<p class="small muted">Showcase backgrounds you earned on the Assembly Line. Pick one to put it behind your whole profile.</p>' +
        '<div class="cos-pick">' + bgs.map((c) => '<button type="button" class="cos-opt' + (c.id === on ? ' on' : '') + '" data-cos="' + esc(c.id) + '" aria-pressed="' + (c.id === on) + '">' +
          '<i class="cos-swatch big cos-bg-' + esc(c.id) + '" aria-hidden="true"></i><span class="small">' + esc(c.name) + '</span></button>').join('') +
          '<button type="button" class="cos-opt' + (on ? '' : ' on') + '" data-cos="" aria-pressed="' + !on + '"><i class="cos-swatch big cos-none" aria-hidden="true"></i><span class="small">None</span></button></div>'
        : '<p class="small muted">Reach the right stations on the <a href="#/line">Assembly Line</a> to earn Showcase backgrounds for your profile. A new one comes out every month.</p>') +
      '</div>';
    for (const b of box.querySelectorAll('[data-cos]')) b.addEventListener('click', async () => {
      b.disabled = true;
      const e = await call('cosmetics.equip', { kind: 'background', id: b.dataset.cos });
      if (!e.ok) { toast(e.error); b.disabled = false; return; }
      applyProfileBackground(view, e.equipped.background);
      toast(e.equipped.background ? 'Showing ' + e.equipped.background.name + '.' : 'Background taken off.');
      draw(Object.assign({}, r, { equipped: e.equipped }));
    });
  };
  call('cosmetics.get', {}).then((r) => { if (r && r.ok) draw(r); });
}

if (typeof document !== 'undefined' && !document.getElementById('cos-style')) {
  const st = document.createElement('style');
  st.id = 'cos-style';
  st.textContent = Object.entries(BACKGROUNDS).map(([id, b]) => '.cos-bg-' + id + '{' + b.css + '}').join('') +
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
