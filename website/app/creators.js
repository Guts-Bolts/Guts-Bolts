// Pages for creators (the server side is worker/creator-subs.js and worker/jobs.js):
//   #/supporters        your Supporters: set a monthly price, who supports you, who you support
//   #/jobs              the hiring board: people hiring and people looking for work (?kind= &role= &q=)
//   #/job/<id>          one post: read it, answer it; the poster reads the answers here
//   #/jobnew?id=<id>    write a post (or change one)
// mountSupportBox() puts the "Support" box on a profile.
// app.js hands over its helpers with creatorPages(ctx).

if (typeof document !== 'undefined' && !document.getElementById('creators-style')) {
  const st = document.createElement('style');
  st.id = 'creators-style';
  st.textContent = [
    '.support-box .support-price{font-size:20px;font-weight:800}',
    '.support-box .support-perk{margin:6px 0}',
    '.support-thanks{border-left:4px solid var(--green);background:rgba(0,160,60,.07);padding:8px 10px;margin:8px 0;white-space:pre-wrap}',
    '.job-filters{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:10px}',
    '.job-filters select,.job-filters input{padding:6px 8px}',
    '.job-row{display:flex;gap:12px;align-items:flex-start;padding:10px 4px;border-bottom:1px solid var(--line);color:inherit;text-decoration:none}',
    '.job-row:hover{background:rgba(0,0,0,.03)}',
    '.job-row b{display:block;font-size:16px}',
    '.job-tag{display:inline-block;font-size:11px;font-weight:700;text-transform:uppercase;letter-spacing:.03em;padding:2px 7px;border-radius:10px;margin-right:4px;background:var(--line)}',
    '.job-tag.hiring{background:#c62828;color:#fff}.job-tag.forhire{background:#1565c0;color:#fff}.job-tag.closed{background:#777;color:#fff}',
    '.job-pay{margin-left:auto;white-space:nowrap;font-weight:700}',
    '.job-text{white-space:pre-wrap}',
    '.job-answer{border-top:1px solid var(--line);padding:8px 0}.job-answer p{margin:4px 0;white-space:pre-wrap}',
    '.sub-table{width:100%;border-collapse:collapse}.sub-table td,.sub-table th{padding:6px 8px;border-bottom:1px solid var(--line);text-align:left}',
    '.sub-table tr.ended td{opacity:.6}',
    '@media (max-width:600px){.job-row{flex-wrap:wrap}.job-pay{margin-left:0}}',
  ].join('');
  document.head.appendChild(st);
}

export const JOB_ROLE_NAMES = { builder: 'Builder', scripter: 'Scripter', modeler: '3D modeler', artist: 'Artist', animator: 'Animator',
  sound: 'Sound and music', ui: 'UI designer', tester: 'Tester', other: 'Something else' };
export const JOB_PAY_NAMES = { bolts: 'Bolts', share: 'A share of earnings', free: 'Unpaid / for fun', talk: 'Let\'s talk' };
const KIND_NAMES = { hiring: 'Hiring', forhire: 'For hire' };
const params = () => new URLSearchParams((location.hash.split('?')[1] || ''));
const day = (t) => new Date(t * 1000).toLocaleDateString(undefined, { month: 'short', day: 'numeric', year: 'numeric' });

// The "Support" box on someone's profile. el: an empty box; u: the profile's user.
export async function mountSupportBox(el, u, ctx) {
  const { html, call, pageCall, signedIn, toast, bolts } = ctx;
  if (!el) return;
  const r = await pageCall('sub.info', { creator: u.id });
  if (!r.ok) return;   // (an older server: no box)
  const draw = (s) => {
    if (!s.open && !s.supporters && !(s.mine && s.mine.active) && !s.self) { el.innerHTML = ''; return; }
    const name = s.creator.username || s.creator.name;
    const mine = s.mine && s.mine.active ? s.mine : null;
    el.innerHTML = html`<div class="box support-box"><h2 class="boxhead">Supporters</h2>
      <p><b>${s.supporters}</b> ${s.supporters === 1 ? 'person supports' : 'people support'} ${s.self ? 'you' : name}.</p>
      ${s.open ? html`<p class="support-price">${bolts(s.price)} <span class="small muted">a month</span></p>` : html`<p class="muted small">${s.self ? 'You\'re not taking supporters.' : name + ' isn\'t taking new supporters right now.'}</p>`}
      ${s.perk ? html`<p class="support-perk">${s.perk}</p>` : ''}
      ${s.thanks && !s.self ? html`<div class="support-thanks"><b>For supporters:</b> ${s.thanks}</div>` : ''}
      ${s.self ? html`<p><a class="btn small" href="#/supporters">Set up Supporters</a></p>`
        : mine ? html`<p class="small">You support ${name} until <b>${day(mine.until)}</b>${mine.renew ? ' (it renews by itself)' : ''}.
            <button class="btn small" data-sub="renew" data-on="${mine.renew ? '' : '1'}">${mine.renew ? 'Stop renewing' : 'Keep renewing'}</button></p>`
          : s.open ? (signedIn() ? html`<p><button class="btn green" data-sub="join">Support ${name}</button></p>
              <p class="small muted">You pay ${s.price} Bolts now, and again each month while you use Guts&amp;Bolts. Stop any time.</p>`
            : html`<p><a class="btn green" href="#/login">Log in to support ${name}</a></p>`) : ''}</div>`.s;
    el.querySelectorAll('[data-sub]').forEach((b) => b.addEventListener('click', async () => {
      if (b.dataset.sub === 'join' && !confirm('Support ' + name + ' for ' + s.price + ' Bolts a month? You pay now, and it renews each month until you stop it.')) return;
      const done = b.dataset.sub === 'join' ? await call('sub.join', { creator: s.creator.id })
        : await call('sub.renew', { creator: s.creator.id, on: !!b.dataset.on });
      if (!done.ok) { toast(done.error); return; }
      if (b.dataset.sub === 'join') toast('Thanks for supporting ' + name + '!');
      draw(done);
    }));
  };
  draw(r);
}

export function creatorPages(ctx) {
  const { html, show, call, pageCall, signedIn, toast, needSignIn, ago, bolts, reportLink } = ctx;
  const me = () => ctx.me();
  const pages = {};

  // --- Supporters ---
  pages.supporters = async () => {
    const head = html`<div class="portal-hero"><div><span class="portal-kicker">G&amp;B CREATORS</span><h1>Supporters</h1>
      <p>Let people who like what you make support you with Bolts every month, and support the creators you like.</p></div></div>`;
    if (!signedIn()) { show(html`${head}${needSignIn('use Supporters')}`); return; }
    const r = await pageCall('sub.mine', {});
    if (!r.ok) { show(html`${head}<p class="error">${r.error}</p>`); return; }
    const st = r.setup, lim = r.limits || { min: 10, max: 5000, days: 30 };
    show(html`${head}
      <div class="box"><h2 class="boxhead">Your Supporters</h2>
        <p>${st.open ? html`You take supporters for ${bolts(st.price)} a month.` : 'You\'re not taking supporters yet.'}
          <b>${r.active}</b> active, and they've given you ${bolts(r.earned)} so far.</p>
        <form class="form" data-sub-setup>
          <p><label>Monthly price in Bolts (${lim.min} to ${lim.max}, or 0 to stop taking supporters)<br>
            <input type="number" name="price" min="0" max="${lim.max}" value="${st.price}" style="width:140px"></label></p>
          <p><label>What supporters get (everyone sees this)<br>
            <input type="text" name="perk" maxlength="300" value="${st.perk}" placeholder="A shout-out in my games' credits" style="width:100%"></label></p>
          <p><label>Thank-you note (only your supporters see this)<br>
            <textarea name="thanks" maxlength="500" rows="3" style="width:100%" placeholder="Thanks! Here's the code for my next game's beta...">${st.thanks}</textarea></label></p>
          <p><button class="btn green">Save</button> <span class="small muted">You get 70% of each month (the same as a sale). Supporters keep the price they joined at if you raise it.</span></p>
        </form>
        ${r.supporters.length ? html`<table class="sub-table"><tr><th>Supporter</th><th>Months</th><th>Pays</th><th>Until</th><th>Given you</th></tr>
          ${r.supporters.map((x) => html`<tr class="${x.active ? '' : 'ended'}"><td>${x.user.userId ? html`<a href="#/user/${x.user.userId}">${x.user.username || x.user.name}</a>` : x.user.name}</td>
            <td>${x.months}</td><td>${x.price}</td><td>${x.active ? day(x.until) + (x.renew ? '' : ' (not renewing)') : 'ended'}</td><td>${x.paid}</td></tr>`)}</table>`
          : html`<p class="muted small">No supporters yet. People find the Support button on your profile.</p>`}</div>
      <div class="box"><h2 class="boxhead">Creators you support</h2>
        ${r.supporting.length ? html`<table class="sub-table"><tr><th>Creator</th><th>Pays</th><th>Until</th><th></th></tr>
          ${r.supporting.map((x) => html`<tr class="${x.active ? '' : 'ended'}"><td><a href="#/user/${x.creator.userId}">${x.creator.username || x.creator.name}</a>
              ${x.thanks ? html`<div class="support-thanks small">${x.thanks}</div>` : ''}</td>
            <td>${x.price}</td><td>${x.active ? day(x.until) + (x.renew ? ' (renews)' : ' (not renewing)') : 'ended'}</td>
            <td>${x.active ? html`<button class="btn small" data-renew="${x.creator.id}" data-on="${x.renew ? '' : '1'}">${x.renew ? 'Stop renewing' : 'Keep renewing'}</button>` : ''}</td></tr>`)}</table>`
          : html`<p class="muted small">You don't support anyone yet. Look for the Support box on a creator's profile.</p>`}
        <p class="small muted">Months renew by themselves the first time you use Guts&amp;Bolts after one runs out, so you're never charged for time you missed.
          If you don't have enough Bolts then, it just stops (and your bell tells you).</p></div>`);
    const form = document.querySelector('[data-sub-setup]');
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('sub.setup', { price: Number(form.price.value) || 0, perk: form.perk.value, thanks: form.thanks.value });
      if (!done.ok) { toast(done.error); return; }
      toast('Saved.');
      pages.supporters();
    });
    document.querySelectorAll('[data-renew]').forEach((b) => b.addEventListener('click', async () => {
      const done = await call('sub.renew', { creator: b.dataset.renew, on: !!b.dataset.on });
      if (!done.ok) { toast(done.error); return; }
      pages.supporters();
    }));
  };

  // --- The hiring board ---
  const jobsHero = html`<div class="portal-hero"><div><span class="portal-kicker">G&amp;B COMMUNITIES</span><h1>Jobs</h1>
      <p>Find builders, scripters and artists to team up with, or let people know you can help.</p>
      <p><a class="btn green" href="#/jobnew">Post a job</a> <a class="btn" href="#/jobs?mine=1">My posts</a></p></div></div>`;
  const safety = html`<p class="small muted">Guts&amp;Bolts doesn't hold or send Bolts for jobs: agree on it together, and pay in parts as the work gets done.
    Never pay with real money, and never give anyone your password.</p>`;
  const payText = (p) => (p.pay === 'bolts' ? bolts(p.bolts) : JOB_PAY_NAMES[p.pay] || p.pay);
  const row = (p) => html`<a class="job-row" href="#/job/${p.id}">
      <div><span class="job-tag ${p.open ? p.kind : 'closed'}">${p.open ? KIND_NAMES[p.kind] : 'Closed'}</span><span class="job-tag">${JOB_ROLE_NAMES[p.role] || p.role}</span>
        <b>${p.title}</b><span class="small muted">by ${p.by.username || p.by.name} &middot; ${ago(p.at)}${p.answers ? ' · ' + p.answers + (p.answers === 1 ? ' answer' : ' answers') : ''}</span></div>
      <span class="job-pay">${payText(p)}</span></a>`;

  pages.jobs = async () => {
    const q = params();
    if (q.get('mine')) {
      if (!signedIn()) { show(html`${jobsHero}${needSignIn('see your posts')}`); return; }
      const r = await pageCall('job.mine', {});
      if (!r.ok) { show(html`${jobsHero}<p class="error">${r.error}</p>`); return; }
      show(html`${jobsHero}<p class="small"><a href="#/jobs">&laquo; All jobs</a></p>
        <div class="box"><h2 class="boxhead">Your posts</h2>${r.posts.length ? r.posts.map(row) : html`<p class="muted">You haven't posted yet.</p>`}</div>
        <div class="box"><h2 class="boxhead">Posts you answered</h2>${r.applied.length ? r.applied.map(row) : html`<p class="muted">None yet.</p>`}</div>`);
      return;
    }
    const kind = q.get('kind') || '', role = q.get('role') || '', text = q.get('q') || '', page = Number(q.get('page')) || 0;
    const r = await pageCall('job.list', { kind, role, q: text, page });
    if (!r.ok) { show(html`${jobsHero}<p class="error">${r.error}</p>`); return; }
    const link = (p) => '#/jobs?' + new URLSearchParams(Object.assign({ kind, role, q: text }, { page: String(p) })).toString();
    show(html`${jobsHero}
      <div class="box"><form class="job-filters" data-job-filter>
          <select name="kind" aria-label="Kind"><option value="">Everything</option>${Object.entries(KIND_NAMES).map(([k, v]) => html`<option value="${k}" ${k === kind ? 'selected' : ''}>${v}</option>`)}</select>
          <select name="role" aria-label="Role"><option value="">Any role</option>${Object.entries(JOB_ROLE_NAMES).map(([k, v]) => html`<option value="${k}" ${k === role ? 'selected' : ''}>${v}</option>`)}</select>
          <input type="search" name="q" value="${text}" placeholder="Search posts" aria-label="Search posts">
          <button class="btn small">Find</button> <span class="small muted">${r.total} open ${r.total === 1 ? 'post' : 'posts'}</span></form>
        ${r.posts.length ? r.posts.map(row) : html`<p class="muted">Nothing here yet. Be the first to <a href="#/jobnew">post a job</a>!</p>`}
        ${r.pages > 1 ? html`<p class="row">${r.page > 0 ? html`<a class="btn small" href="${link(r.page - 1)}">&larr; Newer</a>` : ''}
          <span class="small muted">Page ${r.page + 1} of ${r.pages}</span>${r.page + 1 < r.pages ? html` <a class="btn small" href="${link(r.page + 1)}">Older &rarr;</a>` : ''}</p>` : ''}
        ${safety}</div>`);
    const form = document.querySelector('[data-job-filter]');
    form.addEventListener('submit', (e) => {
      e.preventDefault();
      location.hash = '#/jobs?' + new URLSearchParams({ kind: form.kind.value, role: form.role.value, q: form.q.value }).toString();
    });
  };

  pages.job = async (id) => {
    const r = await pageCall('job.get', { id });
    if (!r.ok) { show(html`<h1>Jobs</h1><p class="error">${r.error}</p><p><a href="#/jobs">&laquo; All jobs</a></p>`); return; }
    const p = r.post, mine = signedIn() && me() && p.by.id === me().id;
    const name = p.by.username || p.by.name;
    show(html`<p class="small"><a href="#/jobs">&laquo; All jobs</a></p>
      <div class="box">
        <p><span class="job-tag ${p.open ? p.kind : 'closed'}">${p.open ? KIND_NAMES[p.kind] : 'Closed'}</span><span class="job-tag">${JOB_ROLE_NAMES[p.role] || p.role}</span></p>
        <h1>${p.title}</h1>
        <p class="small muted">By <a href="#/user/${p.by.userId}">${name}</a> &middot; posted ${ago(p.at)}${p.edited ? ' (changed ' + ago(p.edited) + ')' : ''}
          &middot; ${p.open ? 'open until ' + day(p.until) : 'closed'}</p>
        <p><b>Pay:</b> ${payText(p)}</p>
        <p class="job-text">${p.text}</p>
        ${r.canEdit ? html`<p>${mine ? html`<a class="btn small" href="#/jobnew?id=${p.id}">Change it</a> ` : ''}${p.open ? html`<button class="btn small red" data-job="close">Close it</button>` : ''}</p>` : ''}
        ${!mine ? html`<p class="small"><a href="#/messages/new?to=${p.by.userId}">Message ${name}</a> &middot; ${reportLink('user', p.by.id, name)}</p>` : ''}
        ${safety}</div>
      ${r.apps ? html`<div class="box"><h2 class="boxhead">Answers (${r.apps.length})</h2>
          ${r.apps.length ? r.apps.map((a) => html`<div class="job-answer"><b>${a.by.userId ? html`<a href="#/user/${a.by.userId}">${a.by.username || a.by.name}</a>` : a.by.name}</b>
              <span class="small muted">${ago(a.at)}</span>${a.by.userId ? html` <a class="small" href="#/messages/new?to=${a.by.userId}">Message</a>` : ''}<p>${a.text}</p></div>`)
            : html`<p class="muted">No answers yet.</p>`}</div>`
        : p.open && !r.blocked ? html`<div class="box"><h2 class="boxhead">${r.mine ? 'Your answer' : 'Answer this post'}</h2>
          ${signedIn() ? html`<form class="form" data-job-apply><p class="small muted">Only ${name} can read it. Say what you can do, and link things you've made.</p>
              <textarea name="text" rows="5" maxlength="1000" style="width:100%" required>${r.mine ? r.mine.text : ''}</textarea>
              <p><button class="btn green">${r.mine ? 'Change my answer' : 'Send'}</button></p></form>`
            : needSignIn('answer posts')}</div>` : ''}`);
    const form = document.querySelector('[data-job-apply]');
    if (form) form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('job.apply', { id: p.id, text: form.text.value });
      if (!done.ok) { toast(done.error); return; }
      toast('Sent! ' + name + ' will see it.');
      pages.job(id);
    });
    const close = document.querySelector('[data-job=close]');
    if (close) close.addEventListener('click', async () => {
      if (!confirm('Close this post? Nobody can answer it after that.')) return;
      const done = await call('job.close', { id: p.id });
      if (!done.ok) { toast(done.error); return; }
      pages.job(id);
    });
  };

  pages.jobnew = async () => {
    if (!signedIn()) { show(html`${jobsHero}${needSignIn('post jobs')}`); return; }
    const id = params().get('id') || '';
    let old = null;
    if (id) { const r = await pageCall('job.get', { id }); if (r.ok && r.canEdit) old = r.post; }
    const v = old || { kind: 'hiring', role: 'builder', pay: 'bolts', bolts: 100, title: '', text: '' };
    const opts = (names, cur) => Object.entries(names).map(([k, n]) => html`<option value="${k}" ${k === cur ? 'selected' : ''}>${n}</option>`);
    show(html`<p class="small"><a href="#/jobs">&laquo; All jobs</a></p><div class="box"><h2 class="boxhead">${old ? 'Change your post' : 'Post a job'}</h2>
      <form class="form" data-job-post>
        <div class="row paste-options">
          <label>I'm...<br><select name="kind"><option value="hiring" ${v.kind === 'hiring' ? 'selected' : ''}>Hiring (I need someone)</option>
            <option value="forhire" ${v.kind === 'forhire' ? 'selected' : ''}>For hire (I can help)</option></select></label>
          <label>Role<br><select name="role">${opts(JOB_ROLE_NAMES, v.role)}</select></label>
          <label>Pay<br><select name="pay">${opts(JOB_PAY_NAMES, v.pay)}</select></label>
          <label>Bolts<br><input type="number" name="bolts" min="1" max="1000000" value="${v.bolts || 100}" style="width:120px"></label>
        </div>
        <p><label>Title<br><input type="text" name="title" maxlength="80" value="${v.title}" required style="width:100%" placeholder="Need a scripter for a racing game"></label></p>
        <p><label>Tell people about it<br><textarea name="text" rows="8" maxlength="2000" required style="width:100%"
          placeholder="What's the game? What do you need done (or what can you do)? Link things you've made.">${v.text}</textarea></label></p>
        <p><button class="btn green">${old ? 'Save' : 'Post it'}</button> <span class="small muted">Posts stay up for 30 days. You can have 3 open at once.</span></p>
        ${safety}</form></div>`);
    const form = document.querySelector('[data-job-post]');
    const boltsBox = form.bolts.closest('label');
    const sync = () => { boltsBox.style.display = form.pay.value === 'bolts' ? '' : 'none'; };
    form.pay.addEventListener('change', sync);
    sync();
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const done = await call('job.post', { id: old ? old.id : undefined, kind: form.kind.value, role: form.role.value, pay: form.pay.value,
        bolts: Number(form.bolts.value) || 0, title: form.title.value, text: form.text.value });
      if (!done.ok) { toast(done.error); return; }
      toast(old ? 'Saved.' : 'Posted!');
      location.hash = '#/job/' + done.post.id;
    });
  };

  return pages;
}
