// @mentions: type @name in a forum post, a game comment or a profile wall post, and that
// person gets a bell note ('mention'), which they can switch off in Settings > Notifications.
// src/server/ServerMentions.cpp has the same rules.
//
// The rules:
//   - a mention is @ and then a username (3-20 letters, numbers and _), not stuck to a word
//     before it (so an email like bob@mail.com isn't a mention)
//   - at most kMaxMentions people per post, so one post can't ring the whole site
//   - nobody is rung for mentioning themselves, and nobody who blocked the writer (or who the
//     writer blocked) is rung
//   - someone who already gets a note for the same post (the thread's starter gets 'forum', a
//     game's creator gets 'comment', the wall's owner gets 'wall') isn't rung twice
//   - the note says where: a link of the form forum/t/<id>, game/<id> or user/<number>, which the
//     website opens (website/app/app.js noteLink)

export const kMaxMentions = 5;
const MENTION = /(^|[^A-Za-z0-9_@.])@([A-Za-z0-9_]{3,20})(?![A-Za-z0-9_])/g;

// The usernames mentioned in some text, lower case, each once, in order, at most kMaxMentions.
export function mentionNames(text) {
  const out = [];
  const s = String(text || '');
  MENTION.lastIndex = 0;
  let m;
  while ((m = MENTION.exec(s)) && out.length < kMaxMentions) {
    const name = m[2].toLowerCase();
    if (!out.includes(name)) out.push(name);
  }
  return out;
}

// Only these links go on a mention note.
export const MENTION_LINK = /^(forum\/t|game|user)\/[A-Za-z0-9_-]{1,40}$/;

export function installMentions(Cls) {
  const P = Cls.prototype;
  // me wrote text in a place (words like 'a forum post'); link is where it is (see above);
  // skip holds account ids already rung for this post; canSee(u) says if u may see it.
  // Answers how many people were rung.
  P.notifyMentions = function (me, text, place, link, skip = [], canSee = null) {
    if (!me || me.userId === 0 || !MENTION_LINK.test(link)) return 0;
    let rung = 0;
    for (const name of mentionNames(text)) {
      const u = this.findUsername(name);
      if (!u || u.id === me.id || skip.includes(u.id)) continue;
      if (this.blocks(me, u) || this.blocks(u, me)) continue;
      if (canSee && !canSee(u)) continue;
      this.notify(u, 'mention', (me.username || me.name) + ' mentioned you in ' + place + ': "' +
        String(text).replace(/\s+/g, ' ').slice(0, 60) + '"', link);
      rung++;
    }
    return rung;
  };
}
