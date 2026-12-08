// Settings > Notifications: tick off the kinds of bell notes you don't want (worker/notify-prefs.js
// keeps the list and does the muting; src/server/ServerNotifyPrefs.cpp too).
//   mountNotifySettings(box, call, toast)

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

if (typeof document !== 'undefined' && !document.getElementById('notify-settings-style')) {
  const st = document.createElement('style');
  st.id = 'notify-settings-style';
  st.textContent = '.notify-group{border:0;padding:0;margin:0 0 12px}.notify-group legend{font-weight:700;padding:0;margin-bottom:4px}' +
    '.notify-group label{display:block;margin:2px 0}.notify-buttons{margin:6px 0 10px}';
  document.head.appendChild(st);
}

function draw(box, p) {
  box.innerHTML = '<h2 class="boxhead">Notifications</h2>' +
    '<p class="small muted">Pick which things ring your bell. Untick a kind and you won\'t get those notifications any more ' +
    '(on the website, in the Player or in Studio). You can tick it again any time.</p>' +
    '<p class="notify-buttons"><button class="btn small" type="button" data-notify-all="on">Turn all on</button> ' +
    '<button class="btn small" type="button" data-notify-all="off">Turn all off</button></p>' +
    p.groups.map((g) => '<fieldset class="notify-group"><legend>' + esc(g.name) + '</legend>' +
      g.kinds.map((k) => '<label><input type="checkbox" data-notify-kind="' + esc(k.kind) + '"' + (k.muted ? '' : ' checked') + '> ' +
        esc(k.label) + '</label>').join('') + '</fieldset>').join('') +
    '<p class="small muted">Always on, because they\'re about your account\'s safety, your money or help you asked for: ' +
    p.always.map(esc).join(', ') + '.</p>';
}

export async function mountNotifySettings(box, call, toast) {
  if (!box) return;
  const r = await call('notes.prefs', {});
  if (!r.ok) { box.hidden = true; return; }
  draw(box, r);
  const save = async (args) => {
    const done = await call('notes.mute', args);
    if (!done.ok) { toast(done.error || 'Couldn\'t save that.'); }
    else toast('Notification settings saved.');
    if (done.ok || done.groups) draw(box, done.ok ? done : r);
  };
  box.addEventListener('change', (e) => {
    const t = e.target;
    if (!t || !t.dataset || !t.dataset.notifyKind) return;
    save({ kind: t.dataset.notifyKind, muted: !t.checked });
  });
  box.addEventListener('click', (e) => {
    const b = e.target && e.target.closest ? e.target.closest('[data-notify-all]') : null;
    if (!b) return;
    const all = [...box.querySelectorAll('[data-notify-kind]')].map((c) => c.dataset.notifyKind);
    save({ muted: b.dataset.notifyAll === 'off' ? all : [] });
  });
}
