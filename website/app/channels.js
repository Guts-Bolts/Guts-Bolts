// A group's channels, like a Discord server (worker/group-channels.js is the server side):
//   #/group/<id>/channels/<channel>
// On a computer: the channel list on the left (with categories and unread dots), the chat in the
// middle, and who's in the group on the right. On a phone the list slides in from the left (the
// ☰ button), so the chat gets the whole screen.
// Admins (ranks with "Manage channels" or "manage") get a + to make channels, a gear on each one
// to rename, lock to a rank, set slow mode, move or delete it, and Mute / Delete on messages.
// New messages show up by themselves: the server pings open pages, and we look again every few
// seconds anyway.
import { openMediaPicker, composeChatMessage, REACTIONS } from './media-picker.js';
import { EMOJI_KEYS, emojiFace, emojiName, reactionChoices } from './cosmetics.js';   // emojis earned on the Assembly Line
import { renderInline, embedCards, fillEmbeds } from './embeds.js';

const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const TEXT_MAX = 2000, POLL_MS = 5000, LIST_MS = 20000, GROUP_GAP = 420;
const SLOW = [[0, 'Off'], [5, '5 seconds'], [10, '10 seconds'], [30, '30 seconds'], [60, '1 minute'], [120, '2 minutes'], [300, '5 minutes'], [600, '10 minutes']];
const MUTES = [[10, '10 minutes'], [60, '1 hour'], [1440, '1 day'], [10080, '1 week']];
const ICON = {
  hash: '<svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true"><path d="M9 3 7 21M17 3l-2 18M4 8.5h17M3 15.5h17" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round"/></svg>',
  news: '<svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true"><path d="M3 10v4h3l6 4V6L6 10H3zm13-2a5 5 0 0 1 0 8M18.5 5a9 9 0 0 1 0 14" fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round" stroke-linecap="round"/></svg>',
  lock: '<svg viewBox="0 0 24 24" width="12" height="12" aria-hidden="true"><rect x="5" y="11" width="14" height="10" rx="2" fill="currentColor"/><path d="M8 11V8a4 4 0 0 1 8 0v3" fill="none" stroke="currentColor" stroke-width="2.4"/></svg>',
  gear: '<svg viewBox="0 0 24 24" width="15" height="15" aria-hidden="true"><path fill="currentColor" d="M19.4 13a7.6 7.6 0 0 0 0-2l2.1-1.6-2-3.5-2.5 1a7.4 7.4 0 0 0-1.7-1L15 3h-4l-.4 2.9a7.4 7.4 0 0 0-1.7 1l-2.5-1-2 3.5L6.5 11a7.6 7.6 0 0 0 0 2l-2.1 1.6 2 3.5 2.5-1a7.4 7.4 0 0 0 1.7 1L11 21h4l.4-2.9a7.4 7.4 0 0 0 1.7-1l2.5 1 2-3.5zM13 15.5a3.5 3.5 0 1 1 0-7 3.5 3.5 0 0 1 0 7z"/></svg>',
  plus: '<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><path d="M12 5v14M5 12h14" stroke="currentColor" stroke-width="2.6" stroke-linecap="round"/></svg>',
  menu: '<svg viewBox="0 0 24 24" width="22" height="22" aria-hidden="true"><path d="M4 6h16M4 12h16M4 18h16" stroke="currentColor" stroke-width="2.4" stroke-linecap="round"/></svg>',
  people: '<svg viewBox="0 0 24 24" width="20" height="20" aria-hidden="true"><circle cx="9" cy="8" r="3.5" fill="currentColor"/><path d="M2.5 20a6.5 6.5 0 0 1 13 0z" fill="currentColor"/><circle cx="17" cy="9" r="2.8" fill="currentColor" opacity=".6"/><path d="M15.5 14.2A5.5 5.5 0 0 1 22 20h-5" fill="currentColor" opacity=".6"/></svg>',
  send: '<svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true"><path d="M3 20.5 21 12 3 3.5 5.5 12zM5.5 12H12" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linejoin="round" stroke-linecap="round"/></svg>',
  gif: '<svg viewBox="0 0 28 20" width="24" height="18" aria-hidden="true"><rect x="1" y="1" width="26" height="18" rx="4" fill="none" stroke="currentColor" stroke-width="2"/><text x="14" y="14.5" text-anchor="middle" font-size="9.5" font-weight="800" font-family="system-ui,sans-serif" fill="currentColor">GIF</text></svg>',
  reply: '<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><path d="M10 6 4 12l6 6M4 12h10a6 6 0 0 1 6 6" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg>',
  smile: '<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><circle cx="12" cy="12" r="9" fill="none" stroke="currentColor" stroke-width="2"/><circle cx="9" cy="10" r="1.3" fill="currentColor"/><circle cx="15" cy="10" r="1.3" fill="currentColor"/><path d="M8 14.5c1 1.5 2.4 2.2 4 2.2s3-.7 4-2.2" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"/></svg>',
  pencil: '<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><path fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round" d="M4 20h4L19 9l-4-4L4 16v4z"/></svg>',
  trash: '<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><path d="M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13" fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round"/></svg>',
  mute: '<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><circle cx="12" cy="12" r="9" fill="none" stroke="currentColor" stroke-width="2"/><path d="M5.5 5.5l13 13" stroke="currentColor" stroke-width="2"/></svg>',
};
// "4:58 PM" today, "Yesterday at 4:58 PM", "Oct 9 at 4:58 PM" before.
export function stamp(t) {
  const d = new Date(t * 1000), n = new Date();
  const time = d.toLocaleTimeString(undefined, { hour: 'numeric', minute: '2-digit' });
  if (d.toDateString() === n.toDateString()) return 'Today at ' + time;
  const y = new Date(n); y.setDate(n.getDate() - 1);
  if (d.toDateString() === y.toDateString()) return 'Yesterday at ' + time;
  return d.toLocaleDateString(undefined, d.getFullYear() === n.getFullYear() ? { month: 'short', day: 'numeric' } : { month: 'short', day: 'numeric', year: 'numeric' }) + ' at ' + time;
}
// Messages that follow on from the same person a few minutes apart sit under one name, like Discord.
export function joinsPrevious(prev, m) { return !!prev && prev.by === m.by && !m.reply && m.at - prev.at < GROUP_GAP; }
// The side list's sections: channels grouped by category, in their saved order.
export function sections(channels) {
  const out = [];
  for (const c of channels) {
    const name = c.category || 'Text channels';
    let s = out.find((x) => x.name === name);
    if (!s) out.push(s = { name, list: [] });
    s.list.push(c);
  }
  return out;
}
// The colour of a rank's names (the owner red like our logo, then down the ranks).
const RANK_COLORS = ['#e11d2a', '#e8833a', '#3a8ee8', '#4bb46b', '#b45bd6', '#2fb5b0', '#c9a227'];
function rankColor(level, ranks) {
  if (!level || level <= 1) return '';
  const i = ranks.findIndex((r) => r.level === level);
  return i < 0 ? '' : RANK_COLORS[Math.min(i, RANK_COLORS.length - 1)];
}
function body(text, meName) {
  const cards = [];
  let out = renderInline(text, { media: 'ch-media' }, cards);
  out = out.replace(/(^|[\s>(])@([A-Za-z0-9_]{3,20})\b/g, (all, pre, name) =>
    pre + '<span class="ch-at' + (meName && name.toLowerCase() === meName.toLowerCase() ? ' me' : '') + '">@' + name + '</span>');
  return /^\s*\[media:[^\]]+\]\s*$/.test(String(text || '')) ? out : out + embedCards(cards);
}

// Draws the channels page into `root`. opts: {call, toast, me(), group, ranks, myRank, base,
// channel (id from the address), avatarHead(person, size) -> the round 2D avatar picture's markup, check (the Verified tick), onLive}
export function mountChannels(root, opts) {
  const { call, toast, group: g } = opts;
  const ranks = (opts.ranks || []).slice().sort((a, b) => b.level - a.level);
  const me = () => opts.me() || {};
  const st = { channels: [], canManage: false, muted: 0, ch: null, msgs: [], people: {}, more: false, last: 0, canTalk: false, why: '', mod: false,
    reply: null, editing: 0, newFrom: 0, members: null, loading: true, listOpen: false };
  let pollTimer = 0, listTimer = 0, busy = false;
  const alive = () => root.isConnected;
  const go = (id) => { if (location.hash !== opts.base + '/' + id) location.hash = opts.base + '/' + id; };

  root.innerHTML = '<div class="ch-app"><aside class="ch-side" aria-label="Channels"></aside><div class="ch-scrim" data-close-list></div>' +
    '<section class="ch-main"><header class="ch-top"></header><div class="ch-msgs" aria-live="polite"></div><div class="ch-bottom"></div></section>' +
    '<aside class="ch-members" aria-label="Members"></aside></div>';
  const app = root.querySelector('.ch-app'), side = root.querySelector('.ch-side'), top = root.querySelector('.ch-top'),
    list = root.querySelector('.ch-msgs'), bottom = root.querySelector('.ch-bottom'), membersBox = root.querySelector('.ch-members');

  // ---------- the side list ----------
  function drawSide() {
    const chan = (c) => '<a class="ch-chan' + (st.ch && st.ch.id === c.id ? ' on' : '') + (c.unread ? ' unread' : '') + '" href="' + esc(opts.base + '/' + c.id) + '" data-chan="' + esc(c.id) + '">' +
      '<span class="ch-ico">' + (c.kind === 'news' ? ICON.news : ICON.hash) + '</span><span class="ch-name">' + esc(c.name) + '</span>' +
      (c.see > 1 ? '<span class="ch-lock" title="Only some ranks can see this">' + ICON.lock + '</span>' : '') +
      (c.unread ? '<span class="ch-badge" aria-label="' + c.unread + ' unread">' + (c.unread >= 99 ? '99+' : c.unread) + '</span>' : '') +
      (st.canManage ? '<button type="button" class="ch-gear" data-edit="' + esc(c.id) + '" title="Edit #' + esc(c.name) + '" aria-label="Edit #' + esc(c.name) + '">' + ICON.gear + '</button>' : '') + '</a>';
    side.innerHTML = '<div class="ch-side-head"><b>' + esc(g.name) + '</b><span class="small">' + Number(g.members).toLocaleString() + ' members</span></div>' +
      '<nav class="ch-list">' + sections(st.channels).map((s) => '<div class="ch-cat"><span>' + esc(s.name) + '</span>' +
        (st.canManage ? '<button type="button" class="ch-add" data-new="' + esc(s.name === 'Text channels' ? '' : s.name) + '" title="Make a channel" aria-label="Make a channel in ' + esc(s.name) + '">' + ICON.plus + '</button>' : '') +
        '</div>' + s.list.map(chan).join('')).join('') + '</nav>' +
      (st.canManage ? '<button type="button" class="ch-make" data-new="">' + ICON.plus + ' Make a channel</button>' : '') +
      (st.muted > Date.now() / 1000 ? '<p class="ch-muted-note">You\'re muted in this group until ' + esc(new Date(st.muted * 1000).toLocaleString()) + '.</p>' : '');
  }

  // ---------- the top bar ----------
  function drawTop() {
    const c = st.ch;
    top.innerHTML = '<button type="button" class="ch-menu" data-open-list aria-label="Channels">' + ICON.menu + '</button>' +
      (c ? '<span class="ch-ico">' + (c.kind === 'news' ? ICON.news : ICON.hash) + '</span><b class="ch-title">' + esc(c.name) + '</b>' +
        (c.topic ? '<span class="ch-topic" title="' + esc(c.topic) + '">' + esc(c.topic) + '</span>' : '') +
        (c.slow ? '<span class="ch-pill" title="Slow mode">🐢 ' + esc((SLOW.find(([s]) => s === c.slow) || [0, c.slow + 's'])[1]) + '</span>' : '') : '<b class="ch-title">Channels</b>') +
      '<span class="grow"></span>' +
      (c && st.canManage ? '<button type="button" class="ch-icon-btn" data-edit="' + esc(c.id) + '" title="Edit channel" aria-label="Edit channel">' + ICON.gear + '</button>' : '') +
      '<button type="button" class="ch-icon-btn ch-people-btn" data-toggle-members title="Members" aria-label="Show members">' + ICON.people + '</button>';
  }

  // ---------- messages ----------
  function msgHtml(m, prev) {
    const p = st.people[m.by] || { name: '?', avatar: null, role: '', level: 0 };
    const joined = joinsPrevious(prev, m);
    const color = rankColor(p.level, ranks);
    const meNow = me();
    const tools = [];
    if (st.canTalk) tools.push('<button type="button" data-reply="' + m.id + '" title="Reply" aria-label="Reply">' + ICON.reply + '</button>');
    if (meNow.id && st.channelMember !== false) tools.push('<button type="button" data-react-open="' + m.id + '" title="React" aria-label="React">' + ICON.smile + '</button>');
    if (m.mine) tools.push('<button type="button" data-edit-msg="' + m.id + '" title="Edit" aria-label="Edit">' + ICON.pencil + '</button>');
    if (m.mine || st.mod) tools.push('<button type="button" data-del="' + m.id + '" title="Delete" aria-label="Delete" class="danger">' + ICON.trash + '</button>');
    if (st.mod && !m.mine && p.level < ((opts.myRank && opts.myRank.level) || 256)) tools.push('<button type="button" data-mute="' + esc(m.by) + '" data-name="' + esc(p.name) + '" title="Mute ' + esc(p.name) + '" aria-label="Mute ' + esc(p.name) + '" class="danger">' + ICON.mute + '</button>');
    const reacts = [...REACTIONS, ...EMOJI_KEYS].map((e) => { const who = (m.reacts && m.reacts[e]) || []; return { e, n: who.length, mine: who.includes(meNow.id) }; }).filter((x) => x.n);
    const editing = st.editing === m.id;
    return (st.newFrom && m.id === st.newFrom ? '<div class="ch-new"><span>New</span></div>' : '') +
      '<div class="ch-msg' + (joined ? ' joined' : '') + (m.mine ? ' mine' : '') + (meNow.username && new RegExp('@' + meNow.username + '\\b', 'i').test(m.text) ? ' pinged' : '') + '" data-msg="' + m.id + '">' +
      (m.reply ? (m.reply.hidden ? '<div class="ch-replyline">' + 'Replying to someone you blocked' + '</div>'
        : '<div class="ch-replyline"><span class="ch-replyname">@' + esc(m.reply.name) + '</span> ' + esc(m.reply.text) + '</div>') : '') +
      (joined ? '<span class="ch-time-side">' + esc(new Date(m.at * 1000).toLocaleTimeString(undefined, { hour: 'numeric', minute: '2-digit' })) + '</span>'
        : '<a class="ch-avatar" href="#/user/' + esc(p.userId) + '">' + opts.avatarHead(p, 40) + '</a>' +
          '<div class="ch-who"><a class="ch-author" href="#/user/' + esc(p.userId) + '"' + (color ? ' style="color:' + color + '"' : '') + '>' + esc(p.name) + '</a>' +
          (p.verified ? opts.check : '') + (p.role && p.level > 1 ? '<span class="ch-role">' + esc(p.role) + '</span>' : '') +
          '<span class="ch-time">' + esc(stamp(m.at)) + '</span></div>') +
      (editing ? '<form class="ch-editbox" data-edit-form="' + m.id + '"><textarea maxlength="' + TEXT_MAX + '" rows="2">' + esc(m.text) + '</textarea>' +
          '<div class="small">Enter to save · Esc to cancel</div></form>'
        : '<div class="ch-text">' + body(m.text, meNow.username) + (m.edited ? ' <span class="ch-edited" title="' + esc(stamp(m.edited)) + '">(edited)</span>' : '') + '</div>') +
      (reacts.length ? '<div class="ch-reacts">' + reacts.map((x) => '<button type="button" class="ch-react' + (x.mine ? ' mine' : '') + '" data-react="' + m.id + '" data-emoji="' + esc(x.e) + '" title="' + esc(emojiName(x.e)) + '">' + emojiFace(x.e) + ' <span>' + x.n + '</span></button>').join('') + '</div>' : '') +
      '<div class="ch-pick" hidden data-pick="' + m.id + '">' + reactionChoices(REACTIONS).map((e) => '<button type="button" data-react="' + m.id + '" data-emoji="' + esc(e) + '" aria-label="React ' + esc(emojiName(e)) + '">' + emojiFace(e) + '</button>').join('') + '</div>' +
      (tools.length ? '<div class="ch-tools">' + tools.join('') + '</div>' : '') + '</div>';
  }
  function drawMessages(stick) {
    const atBottom = stick || list.scrollHeight - list.scrollTop - list.clientHeight < 80;
    const c = st.ch;
    if (st.loading) { list.innerHTML = '<p class="ch-empty">Loading…</p>'; return; }
    if (!c) { list.innerHTML = '<p class="ch-empty">No channels you can see yet.</p>'; return; }
    let out = st.more ? '<p class="ch-older"><button type="button" class="btn small" data-older>Load older messages</button></p>'
      : '<div class="ch-start"><div class="ch-start-ico">' + (c.kind === 'news' ? ICON.news : ICON.hash) + '</div><h2>Welcome to #' + esc(c.name) + '!</h2>' +
        '<p>This is the start of the #' + esc(c.name) + ' channel' + (c.topic ? ': ' + esc(c.topic) : '.') + '</p></div>';
    st.msgs.forEach((m, i) => { out += msgHtml(m, i ? st.msgs[i - 1] : null); });
    list.innerHTML = out;
    fillEmbeds(list, call);
    if (atBottom) {
      // (and again once fonts, GIFs and cards have taken their space)
      const down = () => { list.scrollTop = list.scrollHeight; };
      down(); requestAnimationFrame(down); setTimeout(down, 300);
      list.querySelectorAll('img').forEach((img) => img.addEventListener('load', down, { once: true }));
    }
    const editBox = list.querySelector('.ch-editbox textarea');
    if (editBox) { editBox.focus(); editBox.setSelectionRange(editBox.value.length, editBox.value.length); }
  }
  function drawBottom() {
    const c = st.ch;
    if (!c) { bottom.innerHTML = ''; return; }
    if (!st.canTalk) { bottom.innerHTML = '<div class="ch-readonly">' + esc(st.why || 'You can\'t talk in this channel.') + '</div>'; return; }
    const r = st.reply ? st.msgs.find((m) => m.id === st.reply) : null;
    const old = bottom.querySelector('textarea');
    const keep = old ? old.value : '';
    bottom.innerHTML = (r ? '<div class="ch-replying">Replying to <b>' + esc((st.people[r.by] || {}).name || '?') + '</b><button type="button" data-cancel-reply aria-label="Stop replying">×</button></div>' : '') +
      '<form class="ch-compose"><button type="button" class="ch-icon-btn" data-gif title="Add a GIF" aria-label="Add a GIF">' + ICON.gif + '</button>' +
      '<textarea rows="1" maxlength="' + TEXT_MAX + '" placeholder="Message ' + (c.kind === 'news' ? '' : '#') + esc(c.name) + '" aria-label="Message #' + esc(c.name) + '"></textarea>' +
      '<button class="ch-send" aria-label="Send">' + ICON.send + '</button></form>';
    const ta = bottom.querySelector('textarea');
    ta.value = keep;
    grow(ta);
  }
  const grow = (ta) => { ta.style.height = 'auto'; ta.style.height = Math.min(200, ta.scrollHeight) + 'px'; };

  // ---------- members ----------
  async function drawMembers() {
    if (!st.members) {
      membersBox.innerHTML = '<p class="ch-empty small">Loading…</p>';
      const r = await call('groups.members', { id: g.id, rank: '', limit: 100 });
      if (!alive()) return;
      st.members = r.ok ? r.people : [];
    }
    const byRank = [];
    for (const p of st.members) {
      let s = byRank.find((x) => x.rank === p.rank);
      if (!s) byRank.push(s = { rank: p.rank, name: p.role, level: p.rankLevel, list: [] });
      s.list.push(p);
    }
    membersBox.innerHTML = byRank.map((s) => '<div class="ch-cat"><span>' + esc(s.name) + ' — ' + s.list.length + '</span></div>' +
      s.list.sort((a, b) => (b.online - a.online)).map((p) => '<a class="ch-member' + (p.online ? '' : ' away') + '" href="#/user/' + esc(p.userId) + '">' +
        '<span class="ch-mav">' + opts.avatarHead(p, 32) + '<i class="ch-dot' + (p.online ? ' on' : '') + '"></i></span>' +
        '<span><b' + (rankColor(p.rankLevel, ranks) ? ' style="color:' + rankColor(p.rankLevel, ranks) + '"' : '') + '>' + esc(p.username || p.name) + '</b>' +
        (p.playing ? '<small>Playing ' + esc(p.playing) + '</small>' : '') + '</span></a>').join('')).join('');
  }

  // ---------- talking to the server ----------
  async function loadList() {
    const r = await call('groups.channels', { id: g.id });
    if (!alive()) return null;
    if (!r.ok) { list.innerHTML = '<p class="ch-empty error">' + esc(r.error) + '</p>'; return null; }
    st.channels = r.channels; st.canManage = r.canManage; st.muted = r.muted || 0;
    if (st.ch) { const fresh = st.channels.find((c) => c.id === st.ch.id); if (fresh) st.ch = Object.assign(fresh, { unread: 0 }); }
    drawSide();
    return r;
  }
  async function openChannel(id) {
    const c = st.channels.find((x) => x.id === id) || st.channels[0];
    if (!c) { st.loading = false; st.ch = null; drawTop(); drawMessages(); drawBottom(); return; }
    if (c.id !== id) { history.replaceState(null, '', opts.base + '/' + c.id); }
    st.ch = c; st.msgs = []; st.people = {}; st.reply = null; st.editing = 0; st.loading = true; st.listOpen = false; app.classList.remove('list-open');
    const unreadBefore = c.unread;
    drawSide(); drawTop(); drawMessages();
    const r = await call('groups.channelRead', { id: g.id, channel: c.id });
    if (!alive() || st.ch !== c) return;
    st.loading = false;
    if (!r.ok) { list.innerHTML = '<p class="ch-empty error">' + esc(r.error) + '</p>'; bottom.innerHTML = ''; return; }
    take(r, true);
    st.newFrom = unreadBefore && r.messages.length >= unreadBefore ? r.messages[r.messages.length - unreadBefore].id : 0;
    if (st.newFrom && r.messages[r.messages.length - unreadBefore].mine) st.newFrom = 0;
    c.unread = 0;
    drawSide(); drawTop(); drawMessages(true); drawBottom();
    const ta = bottom.querySelector('textarea');
    if (ta && matchMedia('(pointer:fine)').matches) ta.focus();
  }
  function take(r, replace) {
    Object.assign(st.people, r.people || {});
    if (replace) st.msgs = r.messages;
    st.more = replace ? r.more : st.more;
    st.last = Math.max(st.last || 0, r.last || 0);
    st.canTalk = r.canTalk; st.why = r.why; st.mod = r.mod;
    if (r.channel) Object.assign(st.ch, r.channel, { unread: 0 });
  }
  async function poll() {
    if (busy || !st.ch || st.loading || document.visibilityState !== 'visible') return;
    busy = true;
    try {
      const c = st.ch, after = st.msgs.length ? st.msgs[st.msgs.length - 1].id : 0;
      const r = await call('groups.channelRead', { id: g.id, channel: c.id, after });
      if (!alive() || st.ch !== c || !r.ok) return;
      const canTalkBefore = st.canTalk;
      Object.assign(st.people, r.people || {});
      st.canTalk = r.canTalk; st.why = r.why; st.mod = r.mod;
      const fresh = r.messages.filter((m) => !st.msgs.some((x) => x.id === m.id));
      if (fresh.length) { st.msgs.push(...fresh); if (!st.editing) drawMessages(); }
      if (canTalkBefore !== st.canTalk) drawBottom();
    } finally { busy = false; }
  }
  // Edits, reactions and deletes elsewhere: look at the newest page again now and then.
  async function refreshPage() {
    if (!st.ch || st.loading || st.editing || document.visibilityState !== 'visible') return;
    const c = st.ch;
    const r = await call('groups.channelRead', { id: g.id, channel: c.id });
    if (!alive() || st.ch !== c || !r.ok) return;
    const firstShown = r.messages.length ? r.messages[0].id : 0;
    const older = st.msgs.filter((m) => m.id < firstShown);
    take(r, true);
    st.msgs = older.concat(r.messages);
    st.more = older.length ? st.more : r.more;
    drawMessages();
  }

  async function send(text) {
    const c = st.ch;
    const r = await call('groups.channelSend', { id: g.id, channel: c.id, text, reply: st.reply || 0 });
    if (!r.ok) { toast(r.error); return false; }
    Object.assign(st.people, r.people || {});
    st.reply = null; st.newFrom = 0;
    for (const m of r.messages) if (!st.msgs.some((x) => x.id === m.id)) st.msgs.push(m);
    drawMessages(true); drawBottom();
    return true;
  }

  // ---------- making and changing channels ----------
  function channelDialog(c, category) {
    const rankOpts = (val) => ranks.filter((x) => x.level <= ((opts.myRank && opts.myRank.level) || 255)).slice().reverse()
      .map((x) => '<option value="' + x.level + '"' + (x.level === val ? ' selected' : '') + '>' + esc(x.level <= 1 ? 'Everyone in the group' : x.name + ' and up') + '</option>').join('');
    const i = c ? st.channels.findIndex((x) => x.id === c.id) : -1;
    const box = document.createElement('div');
    box.className = 'modal ch-modal';
    box.innerHTML = '<form class="box form ch-dialog"><h2>' + (c ? 'Edit #' + esc(c.name) : 'Make a channel') + '</h2>' +
      '<label>Kind</label><div class="ch-kinds">' +
        '<label class="ch-kind"><input type="radio" name="kind" value="text"' + (!c || c.kind === 'text' ? ' checked' : '') + '>' + ICON.hash + '<span><b>Text</b><small>Chat, GIFs and links</small></span></label>' +
        '<label class="ch-kind"><input type="radio" name="kind" value="news"' + (c && c.kind === 'news' ? ' checked' : '') + '>' + ICON.news + '<span><b>Announcements</b><small>Only ranks that can Shout post</small></span></label></div>' +
      '<label>Name</label><div class="ch-namefield">' + ICON.hash + '<input name="name" maxlength="30" required placeholder="new-channel" value="' + esc(c ? c.name : '') + '"></div>' +
      '<label>Topic <span class="muted small">(optional)</span></label><input name="topic" maxlength="200" placeholder="What\'s this channel for?" value="' + esc(c ? c.topic : '') + '">' +
      '<label>Category <span class="muted small">(the heading it sits under)</span></label><input name="category" maxlength="24" list="ch-cats" placeholder="Text channels" value="' + esc(c ? c.category : category || '') + '">' +
      '<datalist id="ch-cats">' + [...new Set(st.channels.map((x) => x.category).filter(Boolean))].map((x) => '<option value="' + esc(x) + '">').join('') + '</datalist>' +
      '<div class="ch-two"><div><label>Who can see it</label><select name="see">' + rankOpts(c ? c.see : 1) + '</select></div>' +
      '<div><label>Who can talk</label><select name="talk">' + rankOpts(c ? c.talk : 1) + '</select></div></div>' +
      '<label>Slow mode</label><select name="slow">' + SLOW.map(([s, l]) => '<option value="' + s + '"' + ((c ? c.slow : 0) === s ? ' selected' : '') + '>' + l + '</option>').join('') + '</select>' +
      (c ? '<div class="ch-move"><span class="small muted">Place in the list</span><button type="button" class="btn small" data-move="-1"' + (i <= 0 ? ' disabled' : '') + '>Move up</button>' +
        '<button type="button" class="btn small" data-move="1"' + (i >= st.channels.length - 1 ? ' disabled' : '') + '>Move down</button></div>' : '') +
      '<p class="ch-dialog-btns">' + (c ? '<button type="button" class="btn red" data-remove>Delete channel</button>' : '') + '<span class="grow"></span>' +
      '<button type="button" class="btn" data-cancel>Cancel</button><button class="btn blue">' + (c ? 'Save' : 'Make channel') + '</button></p></form>';
    const close = () => box.remove();
    box.addEventListener('click', async (e) => {
      if (e.target === box || e.target.closest('[data-cancel]')) { close(); return; }
      const mv = e.target.closest('[data-move]');
      if (mv) {
        const ids = st.channels.map((x) => x.id), at = ids.indexOf(c.id), to = at + Number(mv.dataset.move);
        if (to < 0 || to >= ids.length) return;
        ids.splice(at, 1); ids.splice(to, 0, c.id);
        const r = await call('groups.channelOrder', { id: g.id, order: ids });
        if (!r.ok) { toast(r.error); return; }
        st.channels = r.channels; drawSide(); close(); channelDialog(st.channels.find((x) => x.id === c.id));
        return;
      }
      if (e.target.closest('[data-remove]')) {
        if (!confirm('Delete #' + c.name + ' and all its messages? This can\'t be undone.')) return;
        const r = await call('groups.channelRemove', { id: g.id, channel: c.id });
        if (!r.ok) { toast(r.error); return; }
        st.channels = r.channels; close(); toast('#' + c.name + ' is gone.');
        if (st.ch && st.ch.id === c.id) go(st.channels[0].id); else drawSide();
      }
    });
    const form = box.querySelector('form');
    form.addEventListener('submit', async (e) => {
      e.preventDefault();
      const see = Number(form.see.value), talk = Math.max(see, Number(form.talk.value));
      const r = await call('groups.channelSave', { id: g.id, channel: c ? c.id : '', name: form.name.value, kind: form.kind.value, topic: form.topic.value,
        category: form.category.value.trim(), see, talk, slow: Number(form.slow.value) });
      if (!r.ok) { toast(r.error); return; }
      st.channels = r.channels; close();
      if (!c) { toast('#' + r.channel.name + ' is ready.'); go(r.channel.id); return; }
      if (st.ch && st.ch.id === c.id) { Object.assign(st.ch, r.channel); drawTop(); drawBottom(); }
      drawSide();
    });
    document.body.append(box);
    form.name.focus();
  }
  function muteDialog(user, name) {
    const box = document.createElement('div');
    box.className = 'modal ch-modal';
    box.innerHTML = '<div class="box ch-dialog"><h2>Mute ' + esc(name) + '?</h2><p class="small muted">They can still read, but can\'t talk or react in any of ' + esc(g.name) + '\'s channels until it runs out. They get told.</p>' +
      '<div class="ch-mutes">' + MUTES.map(([m, l]) => '<button type="button" class="btn" data-minutes="' + m + '">' + l + '</button>').join('') + '</div>' +
      '<p class="ch-dialog-btns"><button type="button" class="btn small" data-minutes="0">Unmute</button><span class="grow"></span><button type="button" class="btn" data-cancel>Cancel</button></p></div>';
    box.addEventListener('click', async (e) => {
      if (e.target === box || e.target.closest('[data-cancel]')) { box.remove(); return; }
      const b = e.target.closest('[data-minutes]');
      if (!b) return;
      const r = await call('groups.channelMute', { id: g.id, user, minutes: Number(b.dataset.minutes) });
      toast(r.ok ? (r.until ? name + ' is muted.' : name + ' can talk again.') : r.error);
      box.remove();
    });
    document.body.append(box);
  }

  // ---------- clicks and keys ----------
  root.addEventListener('click', async (e) => {
    const t = e.target;
    const edit = t.closest('[data-edit]');
    if (edit) { e.preventDefault(); e.stopPropagation(); channelDialog(st.channels.find((x) => x.id === edit.dataset.edit)); return; }
    const make = t.closest('[data-new]');
    if (make) { channelDialog(null, make.dataset.new); return; }
    if (t.closest('[data-open-list]')) { app.classList.add('list-open'); return; }
    if (t.closest('[data-close-list]')) { app.classList.remove('list-open'); return; }
    if (t.closest('[data-toggle-members]')) { app.classList.toggle('members-open'); if (app.classList.contains('members-open')) drawMembers(); return; }
    const chan = t.closest('[data-chan]');
    if (chan && st.ch && chan.dataset.chan === st.ch.id) { app.classList.remove('list-open'); return; }
    if (t.closest('[data-older]')) {
      const c = st.ch, first = st.msgs[0];
      const r = await call('groups.channelRead', { id: g.id, channel: c.id, before: first ? first.id : 0 });
      if (!r.ok || st.ch !== c) return;
      Object.assign(st.people, r.people || {});
      const h = list.scrollHeight;
      st.msgs = r.messages.concat(st.msgs); st.more = r.more;
      drawMessages();
      list.scrollTop = list.scrollHeight - h;
      return;
    }
    const rep = t.closest('[data-reply]');
    if (rep) { st.reply = Number(rep.dataset.reply); drawBottom(); const ta = bottom.querySelector('textarea'); if (ta) ta.focus(); return; }
    if (t.closest('[data-cancel-reply]')) { st.reply = null; drawBottom(); return; }
    const ro = t.closest('[data-react-open]');
    if (ro) {
      const pick = list.querySelector('[data-pick="' + ro.dataset.reactOpen + '"]');
      list.querySelectorAll('.ch-pick').forEach((x) => { if (x !== pick) x.hidden = true; });
      if (pick) pick.hidden = !pick.hidden;
      return;
    }
    const re = t.closest('[data-react]');
    if (re) {
      const r = await call('groups.channelReact', { id: g.id, channel: st.ch.id, message: Number(re.dataset.react), emoji: re.dataset.emoji });
      if (!r.ok) { toast(r.error); return; }
      const i = st.msgs.findIndex((m) => m.id === r.message.id);
      if (i >= 0) st.msgs[i] = r.message;
      drawMessages();
      return;
    }
    const ed = t.closest('[data-edit-msg]');
    if (ed) { st.editing = Number(ed.dataset.editMsg); drawMessages(); return; }
    const del = t.closest('[data-del]');
    if (del) {
      if (!confirm('Delete this message?')) return;
      const id = Number(del.dataset.del);
      const r = await call('groups.channelDeleteMessage', { id: g.id, channel: st.ch.id, message: id });
      if (!r.ok) { toast(r.error); return; }
      st.msgs = st.msgs.filter((m) => m.id !== id);
      drawMessages();
      return;
    }
    const mu = t.closest('[data-mute]');
    if (mu) { muteDialog(mu.dataset.mute, mu.dataset.name); return; }
    if (t.closest('[data-gif]')) {
      openMediaPicker({ onSelect: async (pic) => {
        const ta = bottom.querySelector('textarea');
        const text = composeChatMessage(ta ? ta.value.trim() : '', pic, TEXT_MAX);
        if (text === null) { toast('That message is too long to add a GIF.'); return; }
        if (await send(text)) { const fresh = bottom.querySelector('textarea'); if (fresh) fresh.value = ''; }
      } });
    }
  });
  root.addEventListener('submit', async (e) => {
    const form = e.target;
    if (form.classList.contains('ch-compose')) {
      e.preventDefault();
      const ta = form.querySelector('textarea');
      const text = ta.value.trim();
      if (!text) return;
      ta.disabled = true;
      const ok = await send(text);
      const fresh = bottom.querySelector('textarea');
      if (fresh) { fresh.disabled = false; if (ok) { fresh.value = ''; grow(fresh); } fresh.focus(); }
    }
    if (form.dataset.editForm) { e.preventDefault(); saveEdit(form); }
  });
  async function saveEdit(form) {
    const id = Number(form.dataset.editForm), text = form.querySelector('textarea').value.trim();
    const r = await call('groups.channelEditMessage', { id: g.id, channel: st.ch.id, message: id, text });
    if (!r.ok) { toast(r.error); return; }
    const i = st.msgs.findIndex((m) => m.id === id);
    if (i >= 0) st.msgs[i] = r.message;
    st.editing = 0;
    drawMessages();
  }
  root.addEventListener('keydown', (e) => {
    const ta = e.target;
    if (ta.tagName !== 'TEXTAREA') return;
    const edit = ta.closest('[data-edit-form]');
    if (edit && e.key === 'Escape') { st.editing = 0; drawMessages(); return; }
    if (e.key === 'Enter' && !e.shiftKey && !e.isComposing) {
      e.preventDefault();
      if (edit) saveEdit(edit); else ta.form.requestSubmit();
    }
    // Up arrow in an empty box edits your last message, like Discord.
    if (e.key === 'ArrowUp' && !edit && !ta.value) {
      const last = [...st.msgs].reverse().find((m) => m.mine);
      if (last) { e.preventDefault(); st.editing = last.id; drawMessages(); }
    }
  });
  root.addEventListener('input', (e) => { if (e.target.tagName === 'TEXTAREA') grow(e.target); });

  // ---------- go ----------
  (async () => {
    const r = await loadList();
    if (!r) return;
    // On a phone, the plain #/group/<id>/channels address shows the list first.
    if (!opts.channel && matchMedia('(max-width: 760px)').matches) app.classList.add('list-open');
    await openChannel(opts.channel);
    if (matchMedia('(min-width: 1180px)').matches) { app.classList.add('members-open'); drawMembers(); }
  })();
  let ticks = 0;
  pollTimer = setInterval(() => {
    if (!alive()) { clearInterval(pollTimer); clearInterval(listTimer); return; }
    poll();
    if (++ticks % 6 === 0) refreshPage();
  }, POLL_MS);
  listTimer = setInterval(() => { if (alive() && document.visibilityState === 'visible') loadList(); }, LIST_MS);
  if (opts.onLive) opts.onLive((topic, event) => { if (event === 'channels' && alive()) { poll(); loadList(); } });
}
