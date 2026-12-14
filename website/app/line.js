// The Assembly Line page (#/line): this month's rewards track. worker/assembly-line.js does the
// work (XP, stations, rewards, the Boltworks Club checks); this page only shows it and asks the
// server to collect. app.js hands over its helpers with linePages(ctx), and adds the pages it returns.
//   plaquesBox(plaques)   the plaques row on a profile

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
  const { html, raw, show, call, pageCall, signedIn, toast, clubSvg } = ctx;
  const pages = {};

  const reward = (r) => html`<span class="al-bolts">+${num(r.bolts)} Bolts</span>${r.plaque ? html`<span class="al-pq">${PLAQUES[r.plaque][0]} ${PLAQUES[r.plaque][1]}</span>` : ''}`;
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

  pages.line = async () => {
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
  return pages;
}

// '2026-12' -> 'December 2026 Run' (the server sends the name too; this is for the plaques list).
function runLabel(run) {
  const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
  const m = Number(String(run).slice(5, 7));
  return (months[m - 1] || '') + ' ' + String(run).slice(0, 4) + ' Run';
}
