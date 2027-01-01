// Create > Earnings (#/create/earnings): how many Bolts each thing you made earned you, and the
// fee Guts&Bolts kept. worker/earnings.js (and src/server/ServerEarnings.cpp) work it out.
// app.js hands over its helpers with earningsPage(ctx).

if (typeof document !== 'undefined' && !document.getElementById('earnings-style')) {
  const st = document.createElement('style');
  st.id = 'earnings-style';
  st.textContent = [
    '.earn-split{display:flex;height:14px;border-radius:3px;overflow:hidden;border:1px solid var(--line);margin:6px 0 4px}',
    '.earn-split .you{background:var(--green)}.earn-split .fee{background:var(--red)}',
    '.earn-key{display:flex;gap:14px;flex-wrap:wrap}.earn-key i{display:inline-block;width:10px;height:10px;border-radius:2px;margin-right:4px;vertical-align:-1px}',
    '.earn-key .you{background:var(--green)}.earn-key .fee{background:var(--red)}',
    '.earn-table{width:100%;border-collapse:collapse;font-variant-numeric:tabular-nums}',
    '.earn-table th,.earn-table td{padding:6px 8px;border-bottom:1px solid var(--line);text-align:right;white-space:nowrap}',
    '.earn-table th:first-child,.earn-table td:first-child{text-align:left;white-space:normal}',
    '.earn-table th{font-size:12px;text-transform:uppercase;letter-spacing:.03em;color:var(--muted,#666)}',
    '.earn-table td.fee{color:var(--red)}.earn-table td.you{font-weight:700}',
    '.earn-table tr.child td:first-child{padding-left:26px}.earn-table tr.child td{font-size:13px}',
    '.earn-wrap{overflow-x:auto}',
    '.earn-tiles .stat.you b{color:var(--green)}.earn-tiles .stat.fee b{color:var(--red)}',
    '.earn-charts{display:grid;grid-template-columns:repeat(auto-fit,minmax(240px,1fr));gap:12px}',
    '@media (max-width:600px){.earn-table td:first-child{min-width:130px}.earn-tiles{grid-template-columns:1fr 1fr}.earn-tiles .stat b{font-size:18px}}',
    '.earn-charts .bars rect{fill:var(--green)}.earn-charts .fee .bars rect{fill:var(--red)}',
  ].join('');
  document.head.appendChild(st);
}

export function earningsPage(ctx) {
  const { html, show, pageCall, signedIn, needSignIn, bolts, statBars, KINDS } = ctx;
  const n = (x) => Number(x || 0).toLocaleString();
  const sum = (a) => a.reduce((x, y) => x + y, 0);

  return async (head) => {
    if (!signedIn()) { show(html`${head}${needSignIn('see what you\'ve earned')}`); return; }
    const r = await pageCall('creator.earnings', {});
    if (!r.ok) { show(html`${head}<p class="error">${r.error}</p>`); return; }
    const t = r.totals, share = r.sharePercent, items = r.items;
    const top = items.filter((x) => !x.game);
    const kids = (id) => items.filter((x) => x.game === id);
    const daily = (f) => r.days.map((_, i) => sum(top.map((x) => x[f][i] || 0)));
    const estimated = items.some((x) => x.estimated);
    const tile = (val, label, cls = '') => html`<div class="stat ${cls}"><b>${val}</b><span class="small muted">${label}</span></div>`;
    const youPct = t.gross ? Math.round((t.earned / t.gross) * 100) : share;
    const name = (x) => x.kind === 'game' ? html`<a href="#/game/${x.num || x.id}">${x.name}</a>` : x.name;
    const row = (x, child = false) => html`<tr class="${child ? 'child' : ''}">
        <td>${name(x)} <span class="small muted">${KINDS[x.kind] || (x.kind === 'gamepass' ? 'Game pass' : x.kind === 'devproduct' ? 'Product' : x.kind)}</span>
          ${x.group ? html`<br><span class="small muted">Goes to the group ${x.group}</span>` : ''}</td>
        <td class="you">${n(x.earned)}</td>
        <td class="fee">${x.fees ? '-' + n(x.fees) : '0'}${x.estimated ? '*' : ''}</td>
        <td>${n(x.gross)}${x.estimated ? '*' : ''}</td>
        <td>${x.kind === 'game' ? '' : n(x.sales)}</td>
        <td>${n(x.earned30)}</td>
        <td>${x.uploadFee ? '-' + n(x.uploadFee) : ''}</td></tr>
      ${child ? '' : kids(x.id).map((k) => row(k, true))}`;
    const earners = top.filter((x) => x.earned > 0 || x.sales > 0 || x.uploadFee > 0 || kids(x.id).length);
    const quiet = top.length - earners.length;

    show(html`${head}
      <div class="box"><h2 class="boxhead">Your earnings</h2>
        <p>When someone buys something you made, you get <b>${share}%</b> of what they paid and Guts&amp;Bolts keeps
          <b>${100 - share}%</b> as a fee. That fee pays for the servers that run your games and store your uploads.
          Here's every Bolt, thing by thing.</p>
        <div class="stats-tiles earn-tiles">
          ${tile(bolts(t.earned), 'you earned, all time', 'you')}
          ${tile(bolts(t.fees), 'fees taken, all time', 'fee')}
          ${tile(bolts(t.gross), 'buyers paid, all time')}
          ${tile(bolts(t.earned30), 'you earned, last 30 days', 'you')}
          ${tile(n(t.sales), 'things sold, all time')}
          ${t.uploadFees ? tile(bolts(t.uploadFees), 'upload fees you paid') : ''}
        </div>
        ${t.gross ? html`<div class="earn-split" role="img" aria-label="${youPct}% to you, ${100 - youPct}% fee">
            <span class="you" style="width:${youPct}%"></span><span class="fee" style="width:${100 - youPct}%"></span></div>
          <div class="earn-key small muted"><span><i class="you"></i>You: ${n(t.earned)}</span><span><i class="fee"></i>Fee: ${n(t.fees)}</span></div>` : ''}
        ${t.toGroups ? html`<p class="small muted">${n(t.toGroups)} of those Bolts went to your groups, because their games are in a group.</p>` : ''}
      </div>
      ${t.gross ? html`<div class="box"><h2 class="boxhead">Last 30 days</h2><div class="earn-charts">
          <div><span class="small muted">You earned: ${n(t.earned30)} Bolts</span>${statBars(daily('bolts30'), r.days, 'Bolts earned')}</div>
          <div class="fee"><span class="small muted">Fees taken: ${n(t.fees30)} Bolts</span>${statBars(daily('fees30Days'), r.days, 'Bolts fee')}</div>
        </div><p class="small muted">Days are in UTC; hover a bar to see its day.</p></div>` : ''}
      <div class="box"><h2 class="boxhead">Thing by thing</h2>
        ${earners.length ? html`<div class="earn-wrap"><table class="earn-table">
            <thead><tr><th>What you made</th><th>You got</th><th>Fee</th><th>Buyers paid</th><th>Sold</th><th>Last 30 days</th><th>Upload fee</th></tr></thead>
            <tbody>${earners.map((x) => row(x))}</tbody></table></div>
          <p class="small muted">Game passes, developer products and private servers count on their game, under it.
            ${quiet ? html`${quiet} other ${quiet === 1 ? 'thing' : 'things'} you made ${quiet === 1 ? 'hasn\'t' : 'haven\'t'} earned anything yet.` : ''}</p>
          ${estimated ? html`<p class="small muted">* Some sales happened before fees were counted one by one, so their fee is worked out
            from the ${share}/${100 - share} split.</p>` : ''}`
        : html`<p class="muted">Nothing you made has sold yet. When it does, you'll see the Bolts and the fee here.
            <a href="#/create/stats">See your stats</a>.</p>`}
      </div>`);
  };
}
