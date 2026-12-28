// Linking a desktop app with a code ("like signing in on a TV"), for apps that can't keep a
// secret, like ContentForge (the video maker you download from Guts&Bolts). It's the OAuth 2.0
// "device" kind (RFC 8628). src/server/ServerConnect.cpp has the same rules.
//
//   1. The app asks for a code: POST /api/oauth/device {client_id, scope}  (connect.deviceStart)
//      -> { device_code (the app keeps this to itself), user_code like "BCDF-GHJK",
//           verification_uri, verification_uri_complete, expires_in, interval }
//   2. The app opens verification_uri_complete in the person's browser: the website's
//      #/link?code=BCDF-GHJK page (website/app/link.js). It shows what the app wants, and the
//      person (signed in) presses Approve or Cancel (connect.device / connect.deviceApprove).
//   3. Meanwhile the app asks every few seconds: POST /api/oauth/token
//      {grant_type: urn:ietf:params:oauth:grant-type:device_code, device_code, client_id}
//      -> authorization_pending (not yet), slow_down (asked too fast), access_denied (Cancel),
//         expired_token (too late), or the access token, the same kind "Log in with Guts&Bolts" gives.
//   4. With a token that has "videos.upload", the app starts an upload:
//      POST /api/oauth/videos/start (Authorization: Bearer <token>) {title, text, tags, cat, size, secs, w, h, thumb}
//      (connect.videoStart). It's exactly video.start as that person (same daily limit, same staff
//      check for people who aren't Verified), and it gives back the same /vidup/<id>?t=<token>
//      address, where the app PUTs the file like the website does.
// The person can take the link away any time in Settings > Connected apps.
import { CONNECT_APPS, CONNECT_SCOPES, connectScopes, tokenScopes } from './server.js';

export const DEVICE_GRANT = 'urn:ietf:params:oauth:grant-type:device_code';
export const kDeviceLife = 600;        // a code lasts 10 minutes
export const kDeviceInterval = 5;      // the app asks at most every 5 seconds
export const kDeviceMostWaiting = 300; // codes waiting at once (the oldest go first)
const kTokenLife = 365 * 86400;        // like every connected app's token: a year, or until you disconnect it
// No vowels (so a code never spells a word) and nothing that looks like a number.
const CODE_LETTERS = 'BCDFGHJKLMNPQRSTVWXZ';

const okay = (extra) => Object.assign({ ok: true }, extra || {});
const fail = (error) => ({ ok: false, error });
const oauthFail = (word, why) => Object.assign(fail(why), { oauth: word });
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : '');
const now = () => Math.floor(Date.now() / 1000);

export function newUserCode() {
  const pick = crypto.getRandomValues(new Uint8Array(8));
  const letters = Array.from(pick, (b) => CODE_LETTERS[b % CODE_LETTERS.length]).join('');
  return letters.slice(0, 4) + '-' + letters.slice(4);
}
// What people type: "bcdf ghjk", "BCDFGHJK" and "BCDF-GHJK" are all the same code.
export function tidyUserCode(text) {
  const letters = String(text || '').toUpperCase().replace(/[^A-Z]/g, '');
  return letters.length === 8 ? letters.slice(0, 4) + '-' + letters.slice(4) : '';
}

export function installConnectDevice(Cls, { hashHex, randomHex }) {
  const P = Cls.prototype;

  P.deviceCodes = function () {
    const t = now();
    if (!Array.isArray(this.connect.devices)) this.connect.devices = [];
    const live = this.connect.devices.filter((x) => t - x.at < kDeviceLife);
    if (live.length !== this.connect.devices.length) { this.connect.devices = live; this.dirty.connect = true; }
    return live;
  };
  P.deviceByUserCode = function (code) {
    const tidy = tidyUserCode(code);
    return tidy ? this.deviceCodes().find((x) => x.user === tidy) || null : null;
  };

  // Signed requests from the website's #/link page.
  P.connectDeviceOp = function (name, me, args) {
    const d = this.deviceByUserCode(str(args, 'user_code'));
    if (!d) return fail('That code is wrong or too old (they last ' + kDeviceLife / 60 + ' minutes). Press "Link" in the app again to get a new one.');
    const app = CONNECT_APPS[d.app];
    if (name === 'connect.device')
      return okay({ app: { id: d.app, name: app.name, site: app.site }, code: d.user,
        connected: this.liveTokens(me.id).some((x) => x.app === d.app), done: !!(d.account || d.denied),
        scopes: d.scopes.map((id) => ({ id, text: CONNECT_SCOPES[id] })) });
    if (name === 'connect.deviceApprove') {
      if (d.account || d.denied) return fail('That code was already used. Press "Link" in the app again to get a new one.');
      if (args.ok === false) { d.denied = true; this.dirty.connect = true; return okay({ denied: true }); }
      if (str(args, 'picture')) {
        const bad = this.saveAvatarPicture(me, str(args, 'picture'));
        if (bad) return fail(bad);
      }
      d.account = me.id;
      this.dirty.connect = true;
      return okay({ app: app.name });
    }
    return fail('Unknown request.');
  };

  // Unsigned requests from the app itself (the device code or the access token is the proof).
  P.connectDeviceOpen = function (name, args) {
    const t = now();
    if (name === 'connect.deviceStart') {
      const id = str(args, 'client_id'), app = Object.hasOwn(CONNECT_APPS, id) ? CONNECT_APPS[id] : null;
      if (!app || !app.device) return oauthFail('invalid_client', 'That app can\'t link with a code.');
      const sc = connectScopes(app, str(args, 'scope'));
      if (sc.bad) return oauthFail('invalid_scope', sc.bad);
      const waiting = this.deviceCodes();
      while (waiting.length >= kDeviceMostWaiting) waiting.shift();
      let user = newUserCode();
      while (waiting.some((x) => x.user === user)) user = newUserCode();
      const deviceCode = 'gbd_' + randomHex(32);
      waiting.push({ hash: hashHex(deviceCode), user, app: id, scopes: sc.scopes, at: t, asked: 0, account: '', denied: false });
      this.connect.devices = waiting;
      this.dirty.connect = true;
      const origin = /^https?:\/\/[a-z0-9.:-]+$/i.test(str(args, 'origin')) ? str(args, 'origin') : 'https://gutsandbolts.net';
      return okay({ device_code: deviceCode, user_code: user, verification_uri: origin + '/app/#/link',
        verification_uri_complete: origin + '/app/#/link?code=' + user, expires_in: kDeviceLife, interval: kDeviceInterval });
    }
    if (name === 'connect.token') {   // grant_type = DEVICE_GRANT (server.js sends only those here)
      const id = str(args, 'client_id');
      if (!Object.hasOwn(CONNECT_APPS, id) || !CONNECT_APPS[id].device) return oauthFail('invalid_client', 'That app can\'t link with a code.');
      const hash = hashHex(str(args, 'device_code'));
      const d = str(args, 'device_code') ? this.deviceCodes().find((x) => x.hash === hash && x.app === id) : null;
      if (!d) return oauthFail('expired_token', 'That code is too old (or wrong). Start linking again.');
      const forget = () => { this.connect.devices = this.connect.devices.filter((x) => x !== d); this.dirty.connect = true; };
      if (d.denied) { forget(); return oauthFail('access_denied', 'The person pressed Cancel.'); }
      if (!d.account) {
        const tooSoon = t - d.asked < kDeviceInterval - 1;
        d.asked = t;
        this.dirty.connect = true;
        return tooSoon ? oauthFail('slow_down', 'Ask a bit less often.') : oauthFail('authorization_pending', 'Waiting for the person to press Approve.');
      }
      forget();
      const u = this.users.get(d.account);
      if (!u || u.deleted || u.userId === 0) return oauthFail('access_denied', 'That account is gone.');
      const token = 'gbt_' + randomHex(32);
      this.connect.tokens = this.connect.tokens.filter((x) => x.expires > t && !(x.account === u.id && x.app === id));
      this.connect.tokens.push({ hash: hashHex(token), account: u.id, app: id, at: t, expires: t + kTokenLife, scopes: d.scopes });
      return okay({ access_token: token, token_type: 'Bearer', expires_in: kTokenLife, scope: d.scopes.join(' '),
        user: { id: String(u.userId), username: u.username } });
    }
    if (name === 'connect.videoStart') {
      const tok = this.liveToken(str(args, 'token'));
      const u = tok ? this.users.get(tok.account) : null;
      if (!u || u.deleted || u.banned) return oauthFail('invalid_token', 'That link to your account is wrong, too old, or you took it away. Link the app again.');
      if (!tokenScopes(tok).includes('videos.upload')) return oauthFail('insufficient_scope', 'This app wasn\'t allowed to upload videos. Link it again.');
      const video = {};
      for (const k of ['title', 'text', 'cat', 'thumb', 'game', 'size', 'secs', 'w', 'h', 'tags']) if (k in args) video[k] = args[k];
      return this.videoOp('video.start', u, video);
    }
    return fail('Unknown request.');
  };
}
