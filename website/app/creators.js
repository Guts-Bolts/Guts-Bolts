// Daily and weekly missions: a box on Home, and a toast when a request finishes one.
// The servers: worker/missions.js and src/server/ServerMissions.cpp.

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
