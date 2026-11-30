// Staff > Linked accounts (worker/farmguard.js does the work): who made lots of accounts on one
// device or network, whose free Bolts are waiting for a check, and the buttons to sort it out.
//   mountLinkedAccounts(box, { call, toast, who })   who: an account id to open straight away

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const fmt = (n) => Number(n || 0).toLocaleString();
function ago(t) {
  const s = Math.max(0, Math.floor(Date.now() / 1000) - t);
  if (s < 3600) return Math.max(1, Math.floor(s / 60)) + ' min ago';
  if (s < 86400) return Math.floor(s / 3600) + ' h ago';
  return Math.floor(s / 86400) + ' d ago';
}
const person = (u) => '<a href="#/user/' + esc(u.userId || u.id) + '"><b>' + esc(u.username || u.name) + '</b></a> <span class="small muted">#' +
  esc(u.userId) + (u.created ? ', made ' + ago(u.created) : '') + (u.banned ? ', banned' : '') + '</span>';
const buttons = (id) => '<button class="btn small green" data-farm="release" data-id="' + esc(id) + '">Give the Bolts</button> ' +
  '<button class="btn small" data-farm="drop" data-id="' + esc(id) + '">Throw them away</button> ' +
  '<button class="btn small" data-farm="trust" data-id="' + esc(id) + '" title="For a family, school or club: nothing is held for them again">They\'re fine</button>';

export function mountLinkedAccounts(box, { call, toast, who = '' }) {
  if (!box) return;
  let open = who;

  async function show() {
    box.innerHTML = '<div class="box"><p class="muted">Loading…</p></div>';
    const [list, one] = await Promise.all([call('admin.farmList', {}), open ? call('admin.farmWho', { to: open }) : null]);
    if (!list.ok) { box.innerHTML = '<div class="box"><p class="error">' + esc(list.error) + '</p></div>'; return; }
    const r = list.rules;
    let out = '<div class="box"><h2 class="boxhead">Linked accounts</h2>' +
      '<p class="small muted">So nobody farms free Bolts with lots of accounts. On one device, the first ' + r.deviceFree +
      ' accounts get free Bolts (welcome, daily, playing, levels, promo codes). On one network, the first ' + r.networkNew +
      ' new accounts in ' + r.networkDays + ' days do. Other accounts still work, but their free Bolts wait here for you. ' +
      'Nobody is banned by this: a school or a family can share a network, so look before you throw anything away. ' +
      'We never keep IP addresses, only scrambled fingerprints of them.</p>';
    out += '<form class="row" data-farm-form><input name="who" placeholder="User ID or username" style="max-width:220px" required>' +
      '<button class="btn blue">Show linked accounts</button></form></div>';

    if (one) {
      out += '<div class="box"><h2 class="boxhead">Accounts linked to ' + (one.ok ? esc(one.user.username || one.user.name) : '?') + '</h2>';
      if (!one.ok) out += '<p class="error">' + esc(one.error) + '</p>';
      else {
        out += '<p>' + person(one.user) + '</p><p>' + (one.total ? '<b>' + fmt(one.total) + '</b> other account' + (one.total === 1 ? '' : 's') +
          ' used the same device or network.' : 'No other accounts share a device or network with them.') +
          (one.fine ? ' <span class="badge-pill">Marked fine</span>' : '') + '</p>';
        if (one.held) out += '<p><b>' + fmt(one.held) + '</b> free Bolts are waiting (' + esc(one.why) + '). ' + buttons(one.user.id) + '</p>';
        else if (!one.fine) out += '<p><button class="btn small" data-farm="trust" data-id="' + esc(one.user.id) + '">They\'re fine</button></p>';
        else out += '<p><button class="btn small" data-farm="untrust" data-id="' + esc(one.user.id) + '">Take away "fine"</button></p>';
        if (one.linked.length) out += '<div class="list">' + one.linked.map((x) => '<div><span class="grow">' + person(x.user) + '</span>' +
          '<span class="small muted">same ' + x.how.join(' and ') + (x.made ? ' (made there)' : '') + (x.held ? ', ' + fmt(x.held) + ' Bolts waiting' : '') + '</span> ' +
          '<button class="btn small" data-farm="open" data-id="' + esc(x.user.id) + '">Look</button></div>').join('') + '</div>';
      }
      out += '</div>';
    }

    out += '<div class="box"><h2 class="boxhead">Free Bolts waiting (' + list.waiting.length + ')</h2>';
    out += list.waiting.length ? '<div class="list">' + list.waiting.map((x) => '<div><span class="grow">' + person(x.user) + '<br><span class="small muted">' +
      fmt(x.held) + ' Bolts, ' + esc(x.why || 'linked') + ', ' + fmt(x.linked) + ' linked account' + (x.linked === 1 ? '' : 's') + ', since ' + ago(x.since) + '</span></span> ' +
      '<button class="btn small" data-farm="open" data-id="' + esc(x.user.id) + '">Look</button> ' + buttons(x.user.id) + '</div>').join('') + '</div>'
      : '<p class="muted">Nothing waiting.</p>';
    out += '</div>';

    out += '<div class="box"><h2 class="boxhead">Most accounts on one device</h2>';
    out += list.groups.length ? '<div class="list">' + list.groups.map((g) => '<div><span class="grow"><b>' + g.size + ' accounts</b>: ' +
      g.accounts.map((u) => '<a href="#/staff?tab=linked&who=' + esc(u.id) + '">' + esc(u.username || u.name) + '</a>').join(', ') +
      (g.size > g.accounts.length ? '…' : '') + '</span></div>').join('') + '</div>' : '<p class="muted">No device has more than one account yet.</p>';
    box.innerHTML = out + '</div>';
  }

  box.addEventListener('submit', async (e) => {
    const f = e.target.closest('[data-farm-form]');
    if (!f) return;
    e.preventDefault();
    open = f.who.value.trim();
    show();
  });
  box.addEventListener('click', async (e) => {
    const b = e.target.closest('[data-farm]');
    if (!b) return;
    const act = b.dataset.farm, id = b.dataset.id;
    if (act === 'open') { open = id; show(); window.scrollTo(0, 0); return; }
    if (act === 'drop' && !confirm('Throw these free Bolts away? They can\'t be given back after.')) return;
    b.disabled = true;
    const op = { release: 'admin.farmRelease', drop: 'admin.farmDrop', trust: 'admin.farmTrust', untrust: 'admin.farmTrust' }[act];
    const r = await call(op, act === 'untrust' ? { to: id, on: false } : act === 'trust' ? { to: id, on: true } : { to: id });
    toast(!r.ok ? r.error : act === 'release' ? 'Gave them ' + fmt(r.released) + ' Bolts.' : act === 'drop' ? 'Threw away ' + fmt(r.dropped) + ' Bolts.'
      : act === 'trust' ? 'Marked fine' + (r.released ? ' and gave them ' + fmt(r.released) + ' Bolts.' : '.') : 'No longer marked fine.');
    show();
  });
  show();
}
