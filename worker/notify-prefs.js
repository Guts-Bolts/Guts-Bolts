// Notification settings: switch off the kinds of bell notes you don't want (Settings >
// Notifications). src/server/ServerNotifyPrefs.cpp has the same lists and rules.
//
// How it works:
//   - Every bell note has a kind ('follow', 'sale', 'trade'...). Each account keeps a list of the
//     kinds it muted (u.notifyMuted). notify() in server.js skips a muted kind: no bell note, no
//     live ping, nothing archived.
//   - The kinds are shown in groups (people, your games, shopping...) so the page isn't a wall of
//     28 tick boxes.
//   - A few kinds can't be muted, because they're about your account's safety, your money or a
//     support answer you're waiting for (ALWAYS_ON).
//   - A kind nobody knows about (a typo, or one from an older app) is ignored, so the list can only
//     hold real kinds.
//
// Requests (need a signed-up account):
//   notes.prefs {}                     -> {groups: [{id, name, kinds: [{kind, label, muted}]}], always: [label], muted}
//   notes.mute  {muted: [kind]}        -> same as notes.prefs     (sets the whole list)
//   notes.mute  {kind, muted: bool}    -> same as notes.prefs     (one kind on or off)

export const NOTIFY_GROUPS = [
  { id: 'people', name: 'Friends and people', kinds: [
    ['friendRequest', 'Friend requests'],
    ['friend', 'Someone accepted your friend request'],
    ['follow', 'New followers'],
    ['wall', 'Posts on your profile wall'],
    ['mention', 'Someone @mentioned you'],
    ['party', 'Party invites'],
  ] },
  { id: 'creations', name: 'Your games and items', kinds: [
    ['comment', 'Comments on your games and items'],
    ['sale', 'Someone bought something you made'],
    ['upload', 'Staff checked your upload'],
    ['featured', 'Your game got featured'],
    ['rating', 'Staff changed your game\'s content level'],
    ['testers', 'Early testers (picked to test, tester notes, game is out)'],
    ['launchpad', 'Launchpad updates'],
    ['feedback', 'Player feedback for your games'],
    ['supporter', 'Supporters (someone started supporting you, or your support ended)'],
  ] },
  { id: 'favourites', name: 'Favourites', kinds: [
    ['gameupdate', 'Updates to games you favourited'],
    ['wishlist', 'Wishlist items on sale or cheaper'],
  ] },
  { id: 'shopping', name: 'Shopping and trading', kinds: [
    ['trade', 'Trades'],
    ['auction', 'Auctions (outbid, won, cancelled)'],
    ['gift', 'Gifts'],
  ] },
  { id: 'media', name: 'Videos, Live, Art and more', kinds: [
    ['video', 'Videos (new ones from people you follow, comments, staff checks)'],
    ['stream', 'Someone you follow went live'],
    ['art', 'Art (comments, staff checks)'],
    ['image', 'Image staff checks'],
    ['audio', 'Comments on your sounds'],
    ['academy', 'Someone finished your Academy course'],
    ['press', 'Creator spotlights about you'],
  ] },
  { id: 'together', name: 'Playing and watching together', kinds: [
    ['tournament', 'Tournaments you joined (started, results)'],
    ['watchparty', 'Watch party invites'],
    ['space', 'Invites to a friend\'s space'],
    ['convention', 'Your convention booth'],
  ] },
  { id: 'community', name: 'Groups, forums and more', kinds: [
    ['group', 'Group announcements'],
    ['forum', 'Forum replies'],
    ['calendar', 'Changes to events you\'re going to'],
    ['jam', 'Game jam results and entries'],
    ['board', 'Boards'],
    ['banlist', 'Ban lists you edit'],
    ['roadmap', 'Answers to your roadmap ideas'],
    ['level', 'Level ups'],
    ['line', 'Assembly Line stations reached'],
    ['milestone', 'Playtime milestones'],
    ['job', 'Answers to your hiring board posts'],
  ] },
];

// Can't be muted: account safety, your money and support answers.
export const ALWAYS_ON = [
  ['security', 'Account security (recovery keys, account recovered)'],
  ['appeal', 'Answers to your ban appeals'],
  ['banappeal', 'Game ban appeals'],
  ['rename', 'Staff changed your username'],
  ['support', 'Answers to your support tickets'],
  ['ticket', 'Support tickets (staff)'],
  ['bolts', 'Bolts you bought'],
  ['club', 'Your Boltworks Club membership'],
];

export const MUTABLE_KINDS = new Set(NOTIFY_GROUPS.flatMap((g) => g.kinds.map(([k]) => k)));

// Is this kind of note switched off for this person?
export function isMuted(u, kind) {
  return !!u && MUTABLE_KINDS.has(kind) && Array.isArray(u.notifyMuted) && u.notifyMuted.includes(kind);
}

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });

export function notifyPrefsJson(u) {
  const muted = (Array.isArray(u.notifyMuted) ? u.notifyMuted : []).filter((k) => MUTABLE_KINDS.has(k));
  return {
    groups: NOTIFY_GROUPS.map((g) => ({ id: g.id, name: g.name,
      kinds: g.kinds.map(([kind, label]) => ({ kind, label, muted: muted.includes(kind) })) })),
    always: ALWAYS_ON.map(([, label]) => label),
    muted,
  };
}

export function installNotifyPrefs(Cls) {
  const P = Cls.prototype;
  P.notifyPrefsOp = function (name, me, args) {
    if (me.userId === 0) return fail('Sign up to pick which notifications you get.');
    if (name === 'notes.prefs') return okay(notifyPrefsJson(me));
    // notes.mute
    let muted = (Array.isArray(me.notifyMuted) ? me.notifyMuted : []).filter((k) => MUTABLE_KINDS.has(k));
    if (Array.isArray(args.muted)) {
      muted = [...new Set(args.muted.filter((k) => typeof k === 'string' && MUTABLE_KINDS.has(k)))];
    } else if (typeof args.kind === 'string') {
      if (!MUTABLE_KINDS.has(args.kind)) return fail('That kind of notification can\'t be switched off.');
      muted = muted.filter((k) => k !== args.kind);
      if (args.muted === true) muted.push(args.kind);
    } else return fail('Say which notifications to mute.');
    me.notifyMuted = muted;
    this.saveUser(me);
    return okay(notifyPrefsJson(me));
  };
}
