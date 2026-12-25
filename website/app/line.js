// The Assembly Line page (#/line): this month's rewards track. worker/assembly-line.js does the
// work (XP, stations, rewards, the Boltworks Club checks); this page only shows it and asks the
// server to collect. app.js hands over its helpers with linePages(ctx), and adds the pages it returns.
//   #/line        the track
//   #/line/rewards  every profile reward you can earn (Showcase backgrounds, avatar decorations, emojis)
//   #/line/edit   staff: change this month's and next month's rewards (Bolts and a free catalog item)
//   plaquesBox(plaques)   the plaques row on a profile
import { cosmeticChip, KIND_LABEL, galleryHtml, mountGallery } from './cosmetics.js';   // profile rewards (Showcase backgrounds, avatar decorations)

const num = (n) => Number(n || 0).toLocaleString();
const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const PLAQUES = { bronze: ['🥉', 'Bronze plaque'], silver: ['🥈', 'Silver plaque'], gold: ['🥇', 'Gold plaque'], overclocked: ['⚡', 'Overclocked plaque'] };

// How long until the run ends, in plain words.
function left(ends) {
  const s = Math.max(0, ends - Math.floor(Date.now() / 1000));
  if (s >= 2 * 86400) return Math.floor(s / 86400) + ' days left';
  if (s >= 3600) return Math.floor(s / 3600) + ' hours left';
  return 'less than an hour left';
}

// The plaques someone earned, for their profile (a string of HTML, like levels.js).
export function plaquesBox(plaques) {
  if (!Array.isArray(plaques) || !plaques.length) return '';
  return '<div class="box al-plaques-box"><h2 class="boxhead">Assembly Line plaques</h2><div class="al-plaques">' +
    plaques.map((p) => { const k = PLAQUES[p.kind] || ['🏅', 'Plaque']; return '<span class="al-plaque al-plaque-' + esc(p.kind) + '" title="' + esc(k[1] + ', ' + p.name) + '">' +
      '<b aria-hidden="true">' + k[0] + '</b><span>' + esc(k[1]) + '<small>' + esc(p.name) + '</small></span></span>'; }).join('') + '</div></div>';
}

export function linePages(ctx) {
  const { html, raw, show, call, pageCall, signedIn, toast, clubSvg, avatarSvg } = ctx;
  const pages = {};

  const reward = (r) => html`${r.bolts || !(r.item || r.cosmetic) ? html`<span class="al-bolts">+${num(r.bolts)} Bolts</span>` : ''}${r.plaque ? html`<span class="al-pq">${PLAQUES[r.plaque][0]} ${PLAQUES[r.plaque][1]}</span>` : ''}${
    r.item ? html`<a class="al-item" href="#/item/${r.item.id}" title="A free item for this station">🎁 ${r.item.name}</a>` : ''}${r.cosmetic ? raw(cosmeticChip(r.cosmetic)) : ''}`;
  const state = (lane, s, r) => {
    if (r.got) return html`<span class="al-got">✓ Collected</span>`;
    if (r.ready) return html`<button class="btn green small" data-collect="${lane}" data-station="${s.n}">Collect</button>`;
    if (lane === 'club' && !r.member) return html`<span class="al-lock">🔒 ${r.needName}${r.need === 'obc' ? '' : ' or higher'}</span>`;
    return html`<span class="al-lock">${num(s.xp)} XP</span>`;
  };
  const station = (s, at) => html`<li class="al-station${s.reached ? ' al-reached' : ''}${s.n === at + 1 ? ' al-next' : ''}${s.n % 10 === 0 ? ' al-big' : ''}">
      <div class="al-num">${s.n}</div>
      <div class="al-lane al-main"><span class="al-lane-name">Main Line</span>${reward(s.main)}${state('main', s, s.main)}</div>
      <div class="al-lane al-club al-need-${s.club.need}"><span class="al-lane-name">${raw(clubSvg(s.club.need, 14))} Boltworks Line</span>${reward(s.club)}${state('club', s, s.club)}</div>
    </li>`;

  pages.line = async (sub) => {
    if (sub === 'edit') return editPage();
    if (sub === 'rewards') return rewardsPage();
    const r = await pageCall('line.get', {});
    if (!r.ok) { show(html`<h1>Assembly Line</h1><p class="error">${r.error}</p>`); return; }
    const ln = r.line;
    const into = ln.station >= ln.stations ? 1 : (ln.xp - ln.station * ln.stationXp) / ln.stationXp;
    const pct = Math.round(100 * Math.min(1, ln.station / ln.stations + into / ln.stations));
    const member = !!ln.club;
    show(html`<div class="al">
      <section class="portal-hero al-hero"><div>
        <span class="portal-kicker">${ln.name.toUpperCase()} &middot; ${left(ln.ends)}</span>
        <h1>Assembly Line</h1>
        <p><a class="btn small" href="#/line/rewards">See every profile reward</a>${r.canEdit ? html` <a class="btn small" href="#/line/edit">Edit rewards (staff)</a>` : ''}</p>
        <p>Everything you do on Guts&amp;Bolts moves you down the line: playing, posting, making things and claiming your daily Bolts.
          Every ${num(ln.stationXp)} XP is a new station with Bolts to collect. A new run starts every month.</p>
        ${ln.signedIn ? html`<div class="al-progress">
            <div class="al-progress-top"><b>Station ${ln.station} of ${ln.stations}</b>
              <span class="small muted">${ln.station >= ln.stations ? num(ln.xp) + ' XP. You finished the line!' : num(ln.next - ln.xp) + ' XP to station ' + (ln.station + 1)}</span></div>
            <div class="al-bar" role="progressbar" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${pct}"><i style="width:${pct}%"></i></div>
            ${ln.ready ? html`<button class="btn green big al-all" data-collect-all>Collect all (${ln.ready})</button>` : html`<span class="small muted">Nothing waiting to be collected.</span>`}
          </div>`
        : html`<p><a class="btn green big" href="#/signup">Sign up to start your line</a></p>`}
      </div></section>
      ${ln.signedIn && !member ? html`<div class="box al-join">${raw(clubSvg('bwc', 28))}<div><b>Unlock the Boltworks Line.</b>
          Boltworks Club members get a second reward at every station: Turbo members also get the bigger ones at 5, 15 and 25, and Overclocked
          members get everything, including the Overclocked plaque. Join or move up any time this month and collect the stations you've passed.
          <a href="#/bolts">See Boltworks Club</a></div></div>`
        : ln.signedIn ? html`<div class="box al-join">${raw(clubSvg(ln.club, 28))}<div><b>You're in ${ln.clubName}.</b>
          ${ln.club === 'obc' ? 'Every station on the Boltworks Line is yours.' : html`Stations marked with a higher tier unlock if you move up. <a href="#/bolts">See the tiers</a>`}</div></div>` : ''}
      <ol class="al-track">${ln.list.map((s) => station(s, ln.station))}</ol>
      <div class="box al-how"><h2 class="boxhead">How do I move down the line?</h2><ul>
        <li><b>Play games</b>: every 5 minutes you're in a game counts (up to an hour a day).</li>
        <li><b>Claim your daily Bolts</b> on the <a href="#/bolts">Bolts page</a>.</li>
        <li><b>Post and comment</b> on the forum, groups, art, videos and walls.</li>
        <li><b>Make things</b>: games, items, art, videos, pastes and Academy courses.</li>
        <li><b>Make friends</b>.</li></ul>
        <p class="small muted">It's the same XP as your level, and each thing only counts a few times a day. Main Line rewards you forget to collect
          are collected for you when the month ends; Boltworks Line rewards need your membership when you collect them.</p></div>
      ${raw(plaquesBox((ln.plaques || []).map((p) => ({ run: p.run, kind: p.kind, name: runLabel(p.run) }))))}
    </div>`);
    const collect = async (args, btn) => {
      if (btn) btn.disabled = true;
      const c = await call('line.collect', args);
      if (!c.ok) { toast(c.error); if (btn) btn.disabled = false; return; }
      const bits = [];
      if (c.got) bits.push(num(c.got) + ' Bolts');
      for (const p of c.plaques || []) bits.push('the ' + PLAQUES[p][1]);
      for (const it of c.items || []) bits.push(it.name);
      for (const it of c.cosmetics || []) bits.push('the ' + it.name + ' ' + (KIND_LABEL[it.kind] || 'profile reward').toLowerCase());
      toast(c.heldNote || (bits.length ? 'You got ' + bits.join(' and ') + '!' : 'Collected.'));
      pages.line();
    };
    const all = document.querySelector('[data-collect-all]');
    if (all) all.addEventListener('click', () => collect({}, all));
    for (const b of document.querySelectorAll('[data-collect]'))
      b.addEventListener('click', () => collect({ lane: b.dataset.collect, station: Number(b.dataset.station) }, b));
    const next = document.querySelector('.al-next') || document.querySelector('.al-station:not(.al-reached)');
    if (next && next.scrollIntoView && ln.station > 2) next.scrollIntoView({ block: 'nearest', inline: 'center' });
  };

  // avatarSvg gives app.js's raw(...) wrapper ({s: '<svg...'}), galleryHtml wants the text itself.
  const svgText = (v) => (v && typeof v === 'object' && typeof v.s === 'string' ? v.s : typeof v === 'string' ? v : '');
  // Every profile reward at once, drawn just like on a profile, and which stations give it this month.
  const rewardsPage = async () => {
    const r = await pageCall('line.get', {});
    const where = {};
    for (const s of (r && r.ok && r.line && r.line.list) || [])
      for (const [lane, label] of [['main', 'Main Line'], ['club', 'Boltworks Line']])
        if (s[lane] && s[lane].cosmetic) (where[s[lane].cosmetic.id] = where[s[lane].cosmetic.id] || []).push(label + ', station ' + s.n);
    show(html`<div class="al cosg">
      <section class="portal-hero al-hero"><div>
        <span class="portal-kicker">ASSEMBLY LINE</span>
        <h1>Profile rewards</h1>
        <p>Every Showcase background, avatar decoration and emoji you can earn. Set stations on the Assembly Line give them, and which ones
          change every month. Nobody can buy, sell or trade them: the only way to get one is to earn it.</p>
        <p><a class="btn small" href="#/line">Back to the Assembly Line</a></p>
      </div></section>
      <div id="cosgBox">${raw(galleryHtml({ avatar: svgText(avatarSvg && avatarSvg(null, 110)), smallAvatar: svgText(avatarSvg && avatarSvg(null, 34, [], true)), where }))}</div>
    </div>`);
    mountGallery(document.getElementById('cosgBox'));
  };

  // Staff: change a run's rewards. The server checks everything (staff only, catalog items that
  // aren't Limited, Bolts from 0 to its limit, only this month's and next month's run).
  let editRun = 0, cosmeticList = [];
  const laneForm = (run, s, lane, x) => html`<form class="al-edit-lane${x.changed ? ' al-changed' : ''}" data-run="${run}" data-lane="${lane}" data-n="${s.n}">
      <span class="al-lane-name">${lane === 'main' ? 'Main Line' : html`${raw(clubSvg(x.need, 14))} Boltworks Line`}${x.plaque ? html` <span class="al-pq">${PLAQUES[x.plaque][0]}</span>` : ''}</span>
      <label>Bolts <input type="number" name="bolts" min="0" step="1" value="${x.bolts}" required></label>
      <label>Free item ID <input name="item" value="${x.item ? x.item.id : ''}" placeholder="none" maxlength="80"></label>
      <label>Profile reward <select name="cosmetic">
        <option value=""${x.cosmeticPick ? '' : raw(' selected')}>${x.normalCosmetic ? 'Built-in: ' + x.normalCosmetic.name : 'Built-in: none'}</option>
        ${x.normalCosmetic ? html`<option value="none"${x.cosmeticPick === 'none' ? raw(' selected') : ''}>None</option>` : ''}
        ${(cosmeticList || []).map((c) => html`<option value="${c.id}"${x.cosmeticPick === c.id ? raw(' selected') : ''}>${c.name} (${KIND_LABEL[c.kind] || c.kind})</option>`)}</select></label>
      ${x.item ? html`<a class="al-item${x.item.gone ? ' error' : ''}" href="#/item/${x.item.id}">🎁 ${x.item.name}</a>` : ''}
      <span class="al-edit-buttons"><button class="btn green small">Save</button>
        ${x.changed ? html`<button type="button" class="btn small" data-reset>Put back (${num(x.normal)} Bolts)</button>` : ''}</span>
    </form>`;
  const editPage = async () => {
    const r = await pageCall('admin.lineRewards', {});
    if (!r.ok) { show(html`<h1>Edit Assembly Line rewards</h1><p class="error">${r.error}</p>`); return; }
    draw(r);
  };
  const draw = (r) => {
    const run = r.runs[editRun] || r.runs[0];
    cosmeticList = r.cosmetics || [];
    show(html`<div class="al al-editor">
      <p><a href="#/line">&larr; Assembly Line</a></p>
      <h1>Edit Assembly Line rewards</h1>
      <p class="muted">Change any station's Bolts (0 to ${num(r.boltsMax)}) and add a free item from the catalog, like a hat or a shirt. Paste the item's ID
        (the number in its page's address). People get the item once, when they collect the station; anyone who already owns it just gets the Bolts.
        Limited items can't be used. You can also put a profile reward (a Showcase background or an avatar decoration) on any station, or take a station's built-in one off.
        Plaques and the club tier a station needs stay the same.</p>
      <div class="tabs">${r.runs.map((x, i) => html`<button class="btn small${i === editRun ? ' blue' : ''}" data-run-tab="${i}">${x.name}${x.now ? ' (now)' : ''}</button>`)}</div>
      <ol class="al-edit-list">${run.list.map((s) => html`<li><div class="al-num">${s.n}</div>${laneForm(run.run, s, 'main', s.main)}${laneForm(run.run, s, 'club', s.club)}</li>`)}</ol>
    </div>`);
    for (const b of document.querySelectorAll('[data-run-tab]')) b.addEventListener('click', () => { editRun = Number(b.dataset.runTab); draw(r); });
    for (const f of document.querySelectorAll('.al-edit-lane')) {
      const send = async (extra, btn) => {
        btn.disabled = true;
        const args = Object.assign({ run: f.dataset.run, lane: f.dataset.lane, station: Number(f.dataset.n) }, extra);
        const c = await call('admin.lineRewardSave', args);
        if (!c.ok) { toast(c.error); btn.disabled = false; return; }
        toast(extra.reset ? 'Put back the normal reward.' : 'Saved.');
        draw(c);
      };
      f.addEventListener('submit', (e) => {
        e.preventDefault();
        send({ bolts: Math.floor(Number(f.elements.bolts.value)), item: f.elements.item.value.trim(),
          cosmetic: f.elements.cosmetic ? f.elements.cosmetic.value : '' }, f.querySelector('button'));
      });
      const reset = f.querySelector('[data-reset]');
      if (reset) reset.addEventListener('click', () => send({ reset: true }, reset));
    }
  };
  return pages;
}

// '2026-12' -> 'December 2026 Run' (the server sends the name too; this is for the plaques list).
function runLabel(run) {
  const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
  const m = Number(String(run).slice(5, 7));
  return (months[m - 1] || '') + ' ' + String(run).slice(0, 4) + ' Run';
}
