// Weekly active people, for Staff > Numbers.
//
// "Active" means someone signed up DID something on a day: played someone else's game,
// made or published something, posted, bought or traded, watched or listened, or joined
// something. Just opening the website doesn't count.
//
// Privacy: Supabase never gets the account id. It gets a hash of it mixed with a secret
// salt that is made once and only ever kept inside this server (the "meta" table), so the
// rows can be counted but can't be turned back into a person. One row per person per day
// per kind; rows older than 400 days are thrown away, and deleting your account deletes yours.
//
// The C++ server (src/server) has no Supabase, so it has nothing to count: its admin.numbers
// answers with no "active" part, and the Staff page says so.

// The kinds of action, in the order the Staff page lists them.
export const ACTIVE_KINDS = ['played', 'made', 'posted', 'traded', 'watched', 'joined'];

// Which requests count (when they succeed). "played" is counted in `get` instead, because
// only opening someone else's game counts there.
export const ACTIVE_OPS = {
  // made or published something
  'upload': 'made', 'update': 'made', 'gamelog.post': 'made', 'video.start': 'made', 'stream.start': 'made',
  'art.post': 'made', 'image.upload': 'made', 'academy.publish': 'made',
  // wrote something other people can see
  'forum.post': 'posted', 'forum.reply': 'posted', 'groups.post': 'posted', 'comments.post': 'posted',
  'video.comment': 'posted', 'art.comment': 'posted', 'audio.comment': 'posted', 'stream.chat': 'posted',
  // bought, sold, traded or bid
  'buy': 'traded', 'gift.buy': 'traded', 'resale.buy': 'traded', 'auction.bid': 'traded',
  'trade.send': 'traded', 'trade.accept': 'traded', 'product.buy': 'traded',
  // watched, listened or learned
  'video.get': 'watched', 'stream.get': 'watched', 'audio.listen': 'watched', 'academy.done': 'watched',
  // joined in with other people
  'groups.join': 'joined', 'friends.add': 'joined', 'friends.accept': 'joined', 'events.claim': 'joined',
  'calendar.going': 'joined', 'party.create': 'joined',
};

// How long rows are kept, in days (the trim runs with the daily numbers).
export const ACTIVE_KEEP_DAYS = 400;

// The row for one person, one day, one kind. `who` is the salted hash (see whoHash in
// server.js); the id makes the same row twice in a day a no-op in Supabase.
export function activeRow(who, day, kind) {
  return { id: day + ':' + kind + ':' + who, day, kind, who };
}

// Come-back numbers (retention): one row when someone signs up, with the same hash, so
// Supabase can tell how many new people did something again 1, 7 and 30 days later
// (gb_retention_numbers). One row a person, so the id is just the hash.
export function signupRow(who, day) {
  return { id: who, day, who };
}
