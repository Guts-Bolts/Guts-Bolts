// Daily and weekly missions (a box on Home) and Library licenses with "how to use this" notes
// (on each Library page and the upload form). The servers: worker/missions.js, licenses.js (and src/server's twins).

// The licenses, as the servers know them (worker/licenses.js LICENSES): [key, name, what it means].
export const LICENSES = [
  ['use', 'Free to use', 'Use it in anything you make and change it however you like. No credit needed.'],
  ['credit', 'Free to use with credit', 'Use it and change it, but say who made it (in your game\'s description, for example).'],
  ['asis', 'Use as it is', 'Use it in your things, but don\'t change it or upload it again as your own.'],
  ['look', 'Just to look', 'It\'s here to look at and learn from. Please don\'t use it in your own things.'],
];
export const LICENSE_KINDS = ['model', 'audio', 'decal', 'plugin', 'animation'];
const licenseOf = (k) => LICENSES.find((l) => l[0] === k) || null;

// ---------------------------------------------------------------- licenses
// The upload form's fields (only for kinds that have a license).
export function licenseFields(html, kind) {
  if (!LICENSE_KINDS.includes(kind)) return '';
  return html`<label>License <span class="muted small">(how others may use it)</span></label>
    <select name="license"><option value="">Don't pick one yet</option>
      ${LICENSES.map((l) => html`<option value="${l[0]}">${l[1]}: ${l[2]}</option>`)}</select>
    <label>How to use it <span class="muted small">(optional: a short note shown on its page)</span></label>
    <textarea name="howto" maxlength="1000" rows="3" placeholder="Like: put it in ReplicatedStorage and call :Spawn() from a script."></textarea>`;
}
// What the upload form sends: meta.license and meta.howto.
export function licenseMeta(f, meta) {
  if (!f.license) return meta;
  const out = Object.assign({}, meta || {});
  if (f.license.value) out.license = f.license.value;
  if (f.howto && f.howto.value.trim()) out.howto = f.howto.value.trim();
  return out;
}

// The box on a Library page: its license and how-to note, and (for its creator) a form to change them.
export function mountLicense(el, a, { html, canEdit, call, toast, onSaved }) {
  if (!el || !LICENSE_KINDS.includes(a.kind)) return;
  const meta = a.meta || {}, lic = licenseOf(meta.license);
  el.innerHTML = html`<div class="license-box">
      <h3>License</h3>
      ${lic ? html`<p class="license-name license-${lic[0]}"><b>${lic[1]}</b></p><p class="small">${lic[2]}</p>`
        : html`<p class="small muted">${canEdit ? 'You haven\'t picked a license yet. Pick one so people know how they may use it.' : 'Its creator hasn\'t picked a license yet. Ask them before using it in something you share.'}</p>`}
      ${meta.howto ? html`<h3>How to use this</h3><p class="howto">${meta.howto}</p>` : ''}
      ${canEdit ? html`<details class="license-edit"><summary class="btn small">Change license or note</summary>
        <form class="form" data-license-form>
          <label>License</label><select name="license"><option value="">Not picked</option>
            ${LICENSES.map((l) => html`<option value="${l[0]}"${meta.license === l[0] ? ' selected' : ''}>${l[1]}</option>`)}</select>
          <label>How to use it</label><textarea name="howto" maxlength="1000" rows="3">${meta.howto || ''}</textarea>
          <p><button class="btn green small">Save</button></p></form></details>` : ''}</div>`.s;
  const form = el.querySelector('[data-license-form]');
  if (form) form.addEventListener('submit', async (e) => {
    e.preventDefault();
    const r = await call('asset.license', { id: a.id, license: form.license.value, howto: form.howto.value });
    if (!r.ok) { toast(r.error); return; }
    toast('Saved.');
    Object.assign(a, r.asset);
    mountLicense(el, a, { html, canEdit, call, toast, onSaved });
    if (onSaved) onSaved(r.asset);
  });
}

// ---------------------------------------------------------------- missions
const left = (t) => {
  const s = Math.max(0, t - Math.floor(Date.now() / 1000));
  return s >= 86400 ? Math.ceil(s / 86400) + ' days' : s >= 3600 ? Math.floor(s / 3600) + ' h' : Math.max(1, Math.floor(s / 60)) + ' min';
};
// The missions box on Home. Optional and quiet: no streaks, and it can be hidden.
export async function mountMissions(el, { html, call, toast }) {
  if (!el) return;
  const r = await call('missions.get', {});
  if (!r.ok) { el.innerHTML = ''; return; }
  if (r.hidden) {
    el.innerHTML = html`<p class="small muted missions-hidden">Missions are hidden. <button class="linkish" data-m-show>Show them</button></p>`.s;
    el.querySelector('[data-m-show]').addEventListener('click', async () => { await call('missions.set', { hidden: false }); mountMissions(el, { html, call, toast }); });
    return;
  }
  const row = (m, swaps) => html`<li class="mission ${m.done ? 'done' : ''}">
      <span class="mission-check" aria-hidden="true">${m.done ? '✓' : ''}</span>
      <span class="mission-text">${m.text}${m.need > 1 ? html` <span class="muted small">(${m.got}/${m.need})</span>` : ''}</span>
      <span class="mission-xp small">+${m.xp} XP</span>
      ${!m.done && swaps ? html`<button class="btn tiny" data-m-swap="${m.key}" title="Trade this mission for another (once)">Swap</button>` : ''}
      ${m.need > 1 && !m.done ? html`<span class="mission-bar"><span style="width:${Math.round(100 * m.got / m.need)}%"></span></span>` : ''}</li>`;
  el.innerHTML = html`<div class="box missions-box"><h2 class="boxhead">Missions
      <button class="linkish small" data-m-hide style="float:right" title="You can bring them back any time">Hide</button></h2>
    <p class="small muted">Optional things to try. Nothing to lose: missed ones just go away.</p>
    <h3>Today <span class="muted small">(${left(r.daily.ends)} left)</span></h3>
    <ul class="missions">${r.daily.items.map((m) => row(m, r.daily.swaps))}</ul>
    <h3>This week <span class="muted small">(${left(r.weekly.ends)} left)</span></h3>
    <ul class="missions">${r.weekly.items.map((m) => row(m, r.weekly.swaps))}</ul></div>`.s;
  el.querySelector('[data-m-hide]').addEventListener('click', async () => { await call('missions.set', { hidden: true }); mountMissions(el, { html, call, toast }); });
  for (const b of el.querySelectorAll('[data-m-swap]')) b.addEventListener('click', async () => {
    const s = await call('missions.swap', { key: b.dataset.mSwap });
    if (!s.ok) { toast(s.error); return; }
    mountMissions(el, { html, call, toast });
  });
}
// A toast when a request finished a mission (the servers add missionDone to its reply).
export function missionToast(r, toast) {
  if (!r || !Array.isArray(r.missionDone) || !r.missionDone.length) return;
  toast(r.missionDone.map((m) => 'Mission done: ' + m.text + ' (+' + m.xp + ' XP)').join(' '), 5000);
}
