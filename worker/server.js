// The Guts&Bolts server, running on Cloudflare (a Durable Object), so it stays
// online without anyone's computer. It is a JavaScript copy of the C++ server
// in src/server (same requests, same answers, same rules), with its data in the
// Durable Object's own SQLite database instead of JSON files.
//
// Two ways in:
//   POST /api   one signed request -> one answer (the website, and the apps' requests)
//   GET  /ws    a WebSocket, used like the C++ server's TCP connections: the
//               multiplayer relay (relay.host / relay.join / accept, then a pipe
//               that passes game messages straight through).
//
// If you change a rule here, change it in src/server too (and the other way round).
import { bodyChoices } from './bodyscale.js';
import { DurableObject } from 'cloudflare:workers';
import { readLimitedText } from './http.js';
import { screenFyxaTrainingSource } from './fyxa-dataset-screening.js';
export { readLimitedText } from './http.js';
import wasmModule from '../website/app/gbcrypto.wasm';
import { BUILT_IN_UPDATES } from './updates.js';
import { filterText, nameHasHateWord } from './textfilter.js';
import { MemoryStore } from './memorystore.js';
import { installMcpRelay } from './mcp-relay.js';
import { installGameWeb } from './game-web.js';
import { installBanLists } from './banlists.js';   // creators' ban lists, used across their games
import { installRecoveryChallengeStore } from './recovery-challenges.js';   // one-use "recover my account" challenges
import { recoveryProofOk, isRecoveryPublicKey, isRecoverySignature } from './recovery-key.js';   // recovery keys (signup, add/replace, recover)
import { installNotifyPrefs, isMuted } from './notify-prefs.js';
import { installMentions } from './mentions.js';
import { installCloseFriends, playtimeJson } from './close-friends.js';
import { installGameTakedown, gameDeleted } from './game-takedown.js';   // staff take games down (and undo it)
import { installGameFeedback, FEEDBACK_COSTLY } from './game-feedback.js';   // players send bug reports and ideas to a game's creator   // pinned friends, played with recently, playtime milestones   // @name in forum posts, comments and wall posts rings that person   // Settings > Notifications: mute kinds of bell notes
import { installCreatorSubs, SUB_COSTLY, SUB_LOOK_ONLY } from './creator-subs.js';   // Supporters: back a creator with Bolts every month
import { installJobs, JOB_COSTLY, JOB_LOOK_ONLY } from './jobs.js';   // the hiring board (Communities > Jobs)
import { installEarnings, splitSale } from './earnings.js';   // Create > Earnings: Bolts earned and fees per thing you made
import { installCreatorDashboard, dashboardSeries, DASHBOARD_GUEST_OK, DASHBOARD_COSTLY } from './creator-dashboard.js';   // Create > Stats: page views and favourites over time
import { installTesters, isTester } from './testers.js';   // early testers: a few people play a game before it's public
import { installRatings, ratingAllowed } from './ratings.js';   // content levels from a few questions
import { installLaunchpad } from './launchpad.js';   // Launchpad: staff help picked creators build big games
import { installBackgrounds } from './backgrounds.js';   // a picture behind your avatar on your profile
import { installExperiments, EXPERIMENTS_COSTLY, EXPERIMENTS_GUEST_OK } from './experiments.js';   // A/B tests for creators: versions, custom metrics, results
import { installJourneys, JOURNEYS_COSTLY } from './journeys.js';   // Journeys: branching player paths and where players leave (Sankey)
import { installPromoText } from './promotext.js';   // Promotional text on game listings (events, updates, limited modes)
import { installShareLinks, SHARE_COSTLY, SHARE_GUEST_OK } from './sharelinks.js';   // share links that count clicks, plays and buys
import { installArt, ART_LOOK_ONLY, ART_COSTLY } from './art.js';   // the Art portal: its own product on the site
import { installAudio, AUDIO_LOOK_ONLY, AUDIO_COSTLY } from './audio.js';   // the Audio portal: music and sounds, usable in games
import { installPaste, PASTE_LOOK_ONLY, PASTE_COSTLY } from './paste.js';   // G&B Paste: share code and logs
import { makePoll, pollJson, pollVote, pollWords } from './polls.js';   // polls on forum threads and group wall posts
import { installCalendar, CALENDAR_LOOK_ONLY, CALENDAR_COSTLY } from './calendar.js';   // the events calendar
import { installJams, JAM_LOOK_ONLY, JAM_COSTLY } from './jams.js';   // Game Jams (on the calendar)
// The community roadmap batch: missions, tournaments, watch parties, personal spaces, conventions.
import { installMissions, MISSIONS_COSTLY } from './missions.js';   // daily and weekly missions
import { installTournaments, TOURNEY_LOOK_ONLY, TOURNEY_COSTLY } from './tournaments.js';   // tournaments and ranked seasons
import { installWatchParties, WATCH_COSTLY } from './watch-parties.js';   // watch videos together
import { installSpaces, SPACE_LOOK_ONLY, SPACE_COSTLY } from './personal-spaces.js';   // personal spaces
import { installConvention, CON_LOOK_ONLY, CON_COSTLY } from './convention.js';   // G&B Convention (on the calendar)
import { installDiscover, DISCOVER_LOOK_ONLY, DISCOVER_COSTLY } from './discover.js';   // Game of the Day, hidden gems, friends' games, game lists
import { installSiteSearch, SEARCH_LOOK_ONLY, SEARCH_COSTLY } from './sitesearch.js';   // the search box at the top of every page
import { installGroupPages, GROUP_PAGE_OPS, GROUP_PAGE_LOOK_ONLY, GROUP_PAGE_COSTLY } from './group-pages.js';   // group icons, announcements, members by rank
import { installGroupChannels, CHANNEL_OPS, CHANNEL_COSTLY } from './group-channels.js';   // Discord-style channels in groups
import { installPress, PRESS_LOOK_ONLY, PRESS_COSTLY } from './press.js';   // Press: news, creator spotlights
import { installDiscordPress } from './discord-press.js';   // Discord channel posts -> Press posts (timer in index.js)
import { installDiscordLink } from './discord-link.js';   // linking Discord accounts + the bot's roles (timer in index.js)
import { installImage, IMAGE_LOOK_ONLY, IMAGE_COSTLY } from './image.js';   // G&B Image: put pictures online, share a link
import { installBoards, BOARDS_LOOK_ONLY, BOARDS_COSTLY } from './boards.js';   // G&B Boards: plan with cards in columns
import { installLevels, LEVELS_LOOK_ONLY, LEVELS_COSTLY } from './levels.js';   // levels, XP, daily streaks, profile walls
import { installAssemblyLine, LINE_LOOK_ONLY, LINE_COSTLY } from './assembly-line.js';   // the Assembly Line: monthly rewards track, with a Boltworks Club lane
import { installCosmetics, COSMETICS_COSTLY, EMOJI_IDS } from './cosmetics.js';   // profile rewards from the Assembly Line (Showcase backgrounds)
import { installFarmGuard } from './farmguard.js';   // Farm Guard: no farming free Bolts with lots of accounts
import { installLeaderboards, LEADER_LOOK_ONLY } from './leaderboards.js';   // site-wide top lists (#/leaderboards)
import { installSeo } from './seo.js';   // pages search engines can read (seoAsk)
import { installVideos, VIDEO_LOOK_ONLY, VIDEO_COSTLY } from './videos.js';
import { installConnectDevice, DEVICE_GRANT } from './connect-device.js';   // desktop apps (ContentForge) link with a code   // G&B Videos: upload and watch videos
import { installLicenses, LICENSE_LOOK_ONLY } from './licenses.js';   // licenses + "how to use this" notes on Library uploads
import { installStreams, STREAM_LOOK_ONLY, STREAM_COSTLY } from './streams.js';   // G&B Live: live streams in Videos
import { installAcademy, ACADEMY_LOOK_ONLY, ACADEMY_COSTLY } from './academy.js';   // G&B Academy: courses anyone can write
import { installFyxaCloud } from './fyxa-cloud.js';
import { installClubPay, EARLY_LIST_CLOSED } from './club-pay.js';   // paid Boltworks Club tiers + Bolts packs (Stripe)   // Fyxa answered by Cloudflare's AI, with daily limits
import { installChats } from './chats.js';   // chat panel inbox, Do Not Disturb, voice calls, Lyreto gateway   // HttpService web requests and game secrets   // Studio's AI tools for connected apps (worker/mcp.js)
import { Events, achievementsOf, achievementStats, gameLogView, gameLogPost, gameLogDelete, gameLogFeed,
  kLogTitle, kLogText, kEventName, kEventText } from './extras.js';   // achievements, game update logs, events
import { Roadmap, builtInItems, kRoadTitle, kRoadText, kRoadVersion, kRoadNote } from './roadmap.js';
import BUILT_IN_ROADMAP from './roadmap-gathered.js';   // worker/roadmap/, one file per item (worker/gather-updates.mjs)
import { broadcastSupabase, insertSupabaseRows, listSupabaseFriendActivity, listSupabaseLeaderboards, listSupabaseNotifications, markSupabaseNotificationsRead, supabaseRpc, forgetSupabaseActive } from './supabase.js';
import { ACTIVE_OPS, ACTIVE_KEEP_DAYS, activeRow, signupRow } from './active.js';   // weekly active people (Staff > Numbers)
import { localPathProblem } from './local-paths.js';   // games that point at files on their maker's computer
// Which Supabase tables have a live feed on the website (the Realtime event name).
const LIVE_FEEDS = { gb_auction_events: 'auctions', gb_forum_activity: 'forum' };
// The Supabase tables the server writes to, and the ones whose rows are "latest value wins".
const SUPABASE_TABLES = new Set(['gb_notifications', 'gb_auction_events', 'gb_forum_activity', 'gb_leaderboard_scores', 'gb_play_events', 'gb_search_items', 'gb_friend_activity', 'gb_active_days', 'gb_signup_days']);
const SUPABASE_UPSERT = new Set(['gb_leaderboard_scores', 'gb_search_items']);
// The example games that come with Guts&Bolts: always on the server (as Guts's
// games), so the website and the apps have something to play from day one.
import ballBearingBash from '../games/Ball Bearing Bash.gbscene';
import demolitionYard from '../games/Demolition Yard.gbscene';
import megaWaterSlide from '../games/Mega Water Slide.gbscene';
import nightPlaza from '../games/Night Plaza.gbscene';
import obbyOfDoom from '../games/Obby of Doom.gbscene';
// The starter emotes and animation packs (tools/make_emotes.py), bundled as text like the
// games: the same file src/server reads, so both servers sell the same ones.
import emotesText from '../assets/emotes/emotes.gbemotes';
import emotePicturesText from '../assets/emotes/pictures.gbemotes';
// The Christmas 2026 accessories and the gift boxes that turn into them (tools/make_christmas_2026.py):
// real meshes with painted textures. src/server reads the same file.
import christmas2026Text from '../assets/christmas/christmas-2026.gbitems';
import bodyBundlesText from '../assets/bundles/body-bundles.gbitems';
import meshCatalogText from '../assets/catalog/mesh-catalog.gbitems';
import wardrobeText from '../assets/wardrobe/wardrobe-items.gbitems';
import newYear2027Text from '../assets/new-year/new-year-2027.gbitems';
// since: the app version a game needs. It stays private (only staff see it) until that version
// is released, then goes public by itself (see openWaitingGames). src/server does the same.
const EXAMPLE_GAMES = [
  { id: 'game-ball-bearing-bash', text: ballBearingBash, genres: ['Sports', 'Fighting'], maxPlayers: 10, since: '0.8.3' },
  { id: 'game-demolition-yard', text: demolitionYard, genres: ['Destruction', 'Sandbox'] },
  { id: 'game-mega-water-slide', text: megaWaterSlide, genres: ['Adventure', 'Showcase'] },
  { id: 'game-night-plaza', text: nightPlaza, genres: ['Showcase', 'Town and City'] },
  { id: 'game-obby-of-doom', text: obbyOfDoom, genres: ['Obby'] },
];

// Is version `v` ("0.8.3") at least `want`? Anything that isn't a version isn't.
export function versionAtLeast(v, want) {
  const nums = (x) => (/^\d+(\.\d+)*$/.test(String(x)) ? String(x).split('.').map(Number) : null);
  const a = nums(v), b = nums(want);
  if (!a || !b) return false;
  for (let i = 0; i < Math.max(a.length, b.length); i++) if ((a[i] || 0) !== (b[i] || 0)) return (a[i] || 0) > (b[i] || 0);
  return true;
}

// --- rules (src/online/Protocol.h) ---------------------------------------------
const MAX_API_BODY = 40 * 1024 * 1024;
const kMaxClockSkew = 600;
const kDailyUploadsUnverified = 5;
// Pictures and sounds from creators who aren't Verified wait for a staff check before anyone
// else can see or hear them (the creator and staff can). a.review: 'pending' or 'rejected' (or 'removed': a game staff took down, game-takedown.js).
const REVIEWED_KINDS = ['decal', 'audio', 'tshirt'];
const kCreatorSharePercent = 70;
const kMaxNotes = 50;   // notifications kept per account (the bell)
const kMaxGameUpdateAlerts = 5000;   // most followers one game update rings (the rest still see it in My Feed)
const kMaxWishlistAlerts = 2000;   // most people one price change rings (the rest still see the new price)
const KINDS = ['hat', 'shirt', 'pants', 'audio', 'plugin', 'game', 'decal', 'model', 'hair', 'faceacc', 'neck', 'shoulder', 'waist', 'face', 'tshirt', 'gear', 'animation',
  'emote', 'animpack', 'bundle', 'bodypart'];
const FEE = { hat: 10, shirt: 10, pants: 10, audio: 20, plugin: 20, game: 0, decal: 5, model: 0,
  hair: 10, faceacc: 10, neck: 10, shoulder: 10, waist: 10, face: 0, tshirt: 10, gear: 0, animation: 0, emote: 0, animpack: 0, bundle: 0, bodypart: 0 };
// Accessories: things worn on the body, made (and placed on a mannequin) in Studio's
// Accessory window. Verified creators only. Faces are pictures, and only Guts makes them.
const ACCESSORIES = ['hat', 'hair', 'faceacc', 'neck', 'shoulder', 'waist'];
const isAccessory = (k) => ACCESSORIES.includes(k);
// Only Guts' own accessories and faces can become Limited.
const canBeLimited = (k) => isAccessory(k) || k === 'face';
// Extra information on an item that only the server or staff set (gift boxes, featuring, ratings,
// groups, Boltworks Club items, Limiteds...). An upload can't bring its own: the upload handler drops
// these from "meta". src/server/Server.cpp has the same list (kServerMeta); worker/test/upload-meta-guard
// checks the two match.
export const SERVER_META = ['access', 'auction', 'award', 'builtin', 'clubGift', 'commentsOff', 'exclusive', 'favorites', 'featured', 'giftItem', 'group', 'limitedType', 'lyreto', 'offsaleAt', 'privatePrice', 'promo', 'promoLog', 'promoOnly', 'rating', 'ratingAnswers', 'ratingLog', 'review', 'reviewNote', 'reviewedBy', 'staffOffsale', 'takedown', 'timedFor', 'updated'];
const limitedTypeOf = (a) => a && a.meta && a.meta.limitedType === 'limited' ? 'limited' : 'limited_u';
// Models (objects published from Studio to the Library) are public or private. Verified
// creators can make as many public as they like; everyone else 5 a week.
const kPublicModelsPerWeek = 5;
const kMostPasses = 50;   // game passes per game
// Version history: every time a game is published its old versions are kept, so its creator can
// put one back. The newest 50 are kept (and at most 100 MB of them per game); older ones are
// deleted, oldest first. The live version is never deleted. (src/server has the same.)
const kMaxVersions = 50, kMaxVersionBytes = 100 << 20;
// Animations (published from Studio's Animation Editor) are public or private too, so other
// creators can use them, or not. They're free and have no weekly limit.
// Things that are public or private: games, models, animations, audio and decals.
// Asset privacy: everything you make in Studio or upload (models, animations, audio, decals)
// starts private; its creator ticks "Public" to share it. Private audio, decals and animations
// are left out of the Library, search and their asset page for everyone else, but a game that
// already uses one's ID still loads it (so a creator's private sounds and animations still play
// in their own game: Animation.AnimationId = "gb:<ID>").
// Things nobody gave an access to (made before this rule) stay public. (src/server has the same.)
const hasAccess = (k) => k === 'game' || k === 'model' || k === 'animation' || k === 'audio' || k === 'decal';
const loadsWhenPrivate = (k) => k === 'audio' || k === 'decal' || k === 'animation';
const weekOf = (t) => Math.floor(t / (7 * 86400));
const MAX_SIZE = { audio: 6 << 20, game: 24 << 20, plugin: 512 << 10, decal: 4 << 20, shirt: 1 << 20, pants: 1 << 20, model: 4 << 20,
  hat: 1 << 20, hair: 1 << 20, faceacc: 1 << 20, neck: 1 << 20, shoulder: 1 << 20, waist: 1 << 20, face: 1 << 20, tshirt: 1 << 20, gear: 4 << 20, animation: 1 << 20,
  emote: 256 << 10, animpack: 512 << 10, bundle: 8 << 20, bodypart: 8 << 20 };   // (a detailed body is a lot of numbers)
// Gear: a Tool (made in Studio) sold in the catalog, like Roblox's old gear. Verified
// creators can upload it. You can equip any number of owned gear items, and you get them in games whose
// creator ticked "Allow gear". (src/server has the same rules.)
// Emotes and animation packs: keyframes for the character, sold in the catalog. Only staff
// make them. Owners equip up to kEmoteSlots emotes (the emote menu's slots) and one animation
// pack on the Avatar page; they play in every game. (src/server has the same rules.)
const isEmoteItem = (k) => k === 'emote' || k === 'animpack';
const kEmoteSlots = 8;
const PACK_STATES = ['idle', 'walk', 'run', 'jump', 'fall'];
// Bundles: a pack of catalog items sold together (buying one gives you everything in it), and
// maybe a body change: meta.headless hides the head and face (like the Headless Head). Worn like
// clothes; only staff make them. meta.items lists what's in it. (src/server has the same rules.)
const kBundleMost = 12;   // items in one bundle
// A bundle's new body (made in Studio's Bundles window): rig part name -> {v: x,y,z..., f: corner
// lists, uv?, smooth?, size: [x,y,z], pos: [x,y,z]}. A tidy copy, or a string saying what's wrong.
// (src/online/Protocol.cpp bundleBody has the same rules.)
const BODY_PARTS = ['Head', 'Torso', 'Left Arm', 'Right Arm', 'Left Leg', 'Right Leg'];
const kBodyMostCorners = 20000;
// Bundle pieces: one part of a body bundle, worn on its own like a single body part (the
// Avatar page's Body parts section). Its id is "<bundle id>-<part>", like "137-leftarm", and
// anyone who owns the bundle can wear it. (src/server and the apps know these ids too.)
const PIECE_PARTS = { head: 'Head', torso: 'Torso', leftarm: 'Left Arm', rightarm: 'Right Arm', leftleg: 'Left Leg', rightleg: 'Right Leg' };
const pieceIdOf = (bundleId, part) => bundleId + '-' + part.replace(' ', '').toLowerCase();
// A body part's bones and weights (jiggly hair, tails, soft elbows). Same rules as
// src/online/Protocol.cpp bundleRig. Copies the tidy ones into `part`; '' if fine.
const kBodyMostBones = 32;
function bundleRig(name, p, corners, part) {
  const bad = name + '\'s bones look wrong.';
  const num = (x, lo, hi) => typeof x === 'number' && x >= lo && x <= hi;
  const vec3 = (a, lim) => Array.isArray(a) && a.length === 3 && a.every((x) => num(x, -lim, lim));
  if ('bend' in p) {
    if (typeof p.bend !== 'boolean') return bad;
    if (p.bend) {
      if (name === 'Head' || name === 'Torso') return 'Only arms and legs can bend in the middle.';
      part.bend = true;
    }
  }
  if (!('bones' in p)) return 'w' in p ? bad : '';
  if (!Array.isArray(p.bones) || p.bones.length > kBodyMostBones) return name + ' has too many bones (' + kBodyMostBones + ' at most).';
  const tidy = [];
  for (let i = 0; i < p.bones.length; i++) {
    const b = p.bones[i];
    if (!b || typeof b !== 'object' || Array.isArray(b) || typeof b.name !== 'string') return bad;
    if (!b.name.length || new TextEncoder().encode(b.name).length > 32) return bad;
    const parent = Number.isInteger(b.parent) ? b.parent : -2;
    if (parent < -1 || parent >= i) return bad;
    if (!vec3(b.pos, 16) || !vec3(b.rot, 360)) return bad;
    const type = b.type === undefined ? 'Normal' : b.type;
    if (type !== 'Normal' && type !== 'Jiggle') return 'Bones in a bundle can be Normal or Jiggle.';
    const one = { name: b.name, parent, pos: b.pos, rot: b.rot, type };
    for (const k of ['stiffness', 'damping']) {
      if (!(k in b)) continue;
      if (!num(b[k], 0, 1)) return bad;
      one[k] = b[k];
    }
    if ('gravity' in b) { if (!num(b.gravity, -200, 200)) return bad; one.gravity = b.gravity; }
    if ('length' in b) { if (!num(b.length, 0, 16)) return bad; one.length = b.length; }
    tidy.push(one);
  }
  if (!tidy.length) return '';
  part.bones = tidy;
  if (!('w' in p)) return '';
  if (!Array.isArray(p.w) || p.w.length !== corners) return bad;
  for (const one of p.w) {
    if (!Array.isArray(one) || one.length % 2 || one.length > 8) return bad;
    for (let k = 0; k < one.length; k += 2)
      if (!Number.isInteger(one[k]) || one[k] < 0 || one[k] >= p.bones.length || !num(one[k + 1], 0, 1)) return bad;
  }
  part.w = p.w;
  return '';
}
function bundleBody(body) {
  if (!body || typeof body !== 'object' || Array.isArray(body) || !Object.keys(body).length) return 'That bundle\'s body looks wrong.';
  const numbers = (a, n, lo, hi) => Array.isArray(a) && a.length === n && a.every((x) => typeof x === 'number' && x >= lo && x <= hi);
  const out = {};
  for (const [name, p] of Object.entries(body)) {
    if (!BODY_PARTS.includes(name)) return 'A bundle\'s body can only change the Head, Torso, arms and legs.';
    const bad = name + '\'s mesh looks wrong.';
    if (!p || typeof p !== 'object' || !Array.isArray(p.v) || !Array.isArray(p.f)) return bad;
    if (p.v.length % 3 || p.v.length < 9 || !p.f.length) return bad;
    if (p.v.length / 3 > kBodyMostCorners || p.f.length > kBodyMostCorners) return name + ' has too many corners.';
    if (!p.v.every((x) => typeof x === 'number' && Math.abs(x) <= 1)) return bad;
    const corners = p.v.length / 3;
    for (const face of p.f)
      if (!Array.isArray(face) || face.length < 3 || face.length > 64 || !face.every((k) => Number.isInteger(k) && k >= 0 && k < corners)) return bad;
    if (!numbers(p.size, 3, 0.1, 8)) return name + '\'s size looks wrong.';
    if (!numbers(p.pos, 3, -8, 8)) return name + '\'s position looks wrong.';
    const part = { v: p.v, f: p.f, size: p.size, pos: p.pos, smooth: p.smooth === true };
    if ('uv' in p) {
      if (!Array.isArray(p.uv) || p.uv.length !== p.f.length) return bad;
      for (let i = 0; i < p.uv.length; i++) if (!numbers(p.uv[i], p.f[i].length * 2, -1000, 1000)) return bad;
      part.uv = p.uv;
    }
    const rigProblem = bundleRig(name, p, corners, part);
    if (rigProblem) return rigProblem;
    out[name] = part;
  }
  return out;
}
const isCatalogItem = (k) => isClothing(k) || k === 'gear' || isEmoteItem(k) || k === 'bundle' || k === 'bodypart';   // sold in the catalog
// Inventory on profiles: what someone owns from the catalog, in these groups. (src/server has the same.)
// Sorted like the catalog: a group (accessories, clothing, body...) and the kinds inside it
// (hats, hair, faces, heads...), plus what you made or got from the Library (games, audio,
// models, decals, plugins, animations).
const INVENTORY_CATS = ['all', 'accessories', 'hats', 'hair', 'faceacc', 'neck', 'shoulder', 'waist',
  'clothing', 'shirts', 'tshirts', 'pants', 'body', 'faces', 'heads', 'bodyparts', 'bundles', 'gear', 'emotes', 'emote', 'animpacks',
  'creations', 'games', 'audio', 'models', 'decals', 'plugins', 'animations', 'limited'];
const INVENTORY_KIND = { hats: 'hat', hair: 'hair', faceacc: 'faceacc', neck: 'neck', shoulder: 'shoulder', waist: 'waist',
  shirts: 'shirt', tshirts: 'tshirt', pants: 'pants', faces: 'face', bundles: 'bundle', gear: 'gear', emote: 'emote', animpacks: 'animpack',
  games: 'game', audio: 'audio', models: 'model', decals: 'decal', plugins: 'plugin', animations: 'animation' };
const CREATION_KINDS = ['game', 'audio', 'model', 'decal', 'plugin', 'animation'];
const inInventory = (k) => isCatalogItem(k) || CREATION_KINDS.includes(k);
const isHead = (a) => a.kind === 'bodypart' && a.meta && a.meta.bodyPart === 'Head';
function inventoryCat(cat, a) {
  if (INVENTORY_KIND[cat]) return a.kind === INVENTORY_KIND[cat];
  if (cat === 'accessories') return isAccessory(a.kind);
  if (cat === 'clothing') return a.kind === 'shirt' || a.kind === 'pants' || a.kind === 'tshirt';
  if (cat === 'body') return a.kind === 'face' || a.kind === 'bundle' || a.kind === 'bodypart';
  if (cat === 'heads') return isHead(a);
  if (cat === 'bodyparts') return a.kind === 'bodypart' && !isHead(a);
  if (cat === 'emotes') return isEmoteItem(a.kind);
  if (cat === 'creations') return CREATION_KINDS.includes(a.kind);
  if (cat === 'limited') return !!a.limited;
  return true;
}
// An emote is an animation file ({format: 'gbanim', clip}); an animation pack is
// {format: 'gbanimpack', clips: {idle, walk, run, jump, fall}} with at least one of them.
// A clip needs keyframes, and at most 30 seconds of them. "" if it's fine.
function clipProblem(c) {
  if (!c || typeof c !== 'object' || Array.isArray(c) || !Array.isArray(c.keys) || !c.keys.length) return 'it has no keyframes';
  if (c.keys.length > 600) return 'it has too many keyframes';
  for (const k of c.keys) {
    if (!k || typeof k !== 'object' || typeof k.t !== 'number' || !(k.t >= 0 && k.t <= 30)) return 'its keyframes must be between 0 and 30 seconds';
    if (!k.poses || typeof k.poses !== 'object' || Array.isArray(k.poses)) return 'a keyframe has no poses';
  }
  return '';
}
function emoteProblem(kind, data) {
  let m = null;
  try { m = JSON.parse(new TextDecoder().decode(data)); } catch { m = null; }
  if (kind === 'emote') {
    if (!m || m.format !== 'gbanim' || !m.clip) return 'An emote must be an animation made in Studio\'s Animation Editor.';
    const p = clipProblem(m.clip);
    return p ? 'That emote won\'t play: ' + p + '.' : '';
  }
  if (!m || m.format !== 'gbanimpack' || !m.clips || typeof m.clips !== 'object') return 'That isn\'t an animation pack.';
  const states = Object.keys(m.clips);
  if (!states.length || states.some((st) => !PACK_STATES.includes(st))) return 'An animation pack has idle, walk, run, jump and fall animations (and nothing else).';
  for (const st of states) {
    const p = clipProblem(m.clips[st]);
    if (p) return 'The pack\'s ' + st + ' animation won\'t play: ' + p + '.';
  }
  return '';
}
function gearProblem(data) {
  let m = null;
  try { m = JSON.parse(new TextDecoder().decode(data)); } catch { m = null; }
  if (!m || m.format !== 'gbmodel' || !Array.isArray(m.nodes) || m.nodes.length !== 1) return 'Gear must be one Tool published from Studio.';
  if (!m.nodes[0] || m.nodes[0].kind !== 'Tool') return 'Gear must be a Tool (with a Handle part inside).';
  return '';
}
// Shirts and pants can have a picture: a PNG laid out like the clothing template.
const kTemplateW = 585, kTemplateH = 559;
const pngSize = (d) => (d.length > 24 && [0x89, 0x50, 0x4e, 0x47].every((v, i) => d[i] === v)
  ? [(d[16] << 24 | d[17] << 16 | d[18] << 8 | d[19]) >>> 0, (d[20] << 24 | d[21] << 16 | d[22] << 8 | d[23]) >>> 0] : null);
const maxSize = (k) => MAX_SIZE[k] || 64 * 1024;
const sizeText = (n) => n >= 1 << 20 ? (n >> 20) + ' MB' : (n >> 10) + ' KB';   // "8 MB", "512 KB"
const sameBytes = (x, y) => x.length === y.length && x.every((b, i) => b === y[i]);
// A short fingerprint of some bytes (FNV-1a and the length): the same bytes, the same text.
function fingerprint(bytes) {
  let h = 0x811c9dc5;
  for (let i = 0; i < bytes.length; i++) h = Math.imul(h ^ bytes[i], 0x01000193);
  return (h >>> 0).toString(16) + ':' + bytes.length;
}
const isClothing = (k) => k === 'shirt' || k === 'pants' || k === 'tshirt' || k === 'face' || isAccessory(k);   // anything you wear
// T-shirts: any picture, worn flat on the front of the torso (over a shirt, if there is one).
const kTShirtMaxSide = 1024;
const jpgFile = (d) => d.length > 3 && d[0] === 0xff && d[1] === 0xd8 && d[2] === 0xff;
function tshirtProblem(data) {
  const size = pngSize(data);
  if (!size && !jpgFile(data)) return 'T-shirts must be .png or .jpg pictures.';
  if (size && (size[0] > kTShirtMaxSide || size[1] > kTShirtMaxSide)) return 'T-shirt pictures can be at most ' + kTShirtMaxSide + ' x ' + kTShirtMaxSide + '.';
  return '';
}
// Decals and audio are free-use assets: anyone can put them in their games.
const alwaysFree = (k) => k === 'decal' || k === 'audio' || k === 'animation';
// Why an account was banned (staff pick one). Shown to the banned player.
const BAN_REASONS = {
  sexual: 'Sexual content',
  extremism: 'Violent extremism',
  harassment: 'Harassment or bullying',
  hate: 'Hate speech or discrimination',
  threats: 'Threats of violence',
  selfharm: 'Promoting self-harm',
  scam: 'Scamming or phishing',
  personal: 'Sharing personal information',
  exploit: 'Cheating or exploiting',
  spam: 'Spam',
  impersonation: 'Impersonation',
  inappropriate: 'Inappropriate content',
  underage: 'Underage safety violation',
  other: 'Breaking the rules',
};
const banMessage = (u) => 'This account has been banned' + (u.banReason && BAN_REASONS[u.banReason]
  ? ' for: ' + BAN_REASONS[u.banReason] + '.' : '.') + (u.banNote ? ' Note from staff: ' + u.banNote : '');
const kMaxWarnings = 30;   // kept per account (oldest dropped)
const kOnlineFor = 150;                       // ServerFriends.cpp
const kMaxFriends = 200, kMaxRequests = 100;
const kMaxFollowing = 2000;
// Saved outfits, favourite games, "continue playing" and private messages (ServerSocial in
// src/server/Server.cpp has the same limits).
const kMaxOutfits = 30, kMaxFavorites = 200, kMaxRecent = 30;
const kMaxItemFavorites = 500;   // catalog items on your wishlist (hearted on the item's page)
const kMaxInbox = 100, kMaxSent = 50, kMessagesPerDay = 40;
// Classic profiles: an "About me" blurb, a "Right now I'm..." status (the last few
// make up your friends' My Feed), and player badges earned by doing things.
const kMaxBlurb = 1000, kMaxStatus = 140, kMaxPosts = 10, kStatusesPerDay = 30;
// Blocking and reports (ServerSafety.cpp has the same).
const kMaxBlocked = 200, kReportsPerDay = 20, kMaxReports = 3000, kBulkReports = 100;   // (kBulkReports: closed at once by admin.closeReports)
// The staff action log: what staff did (bans, checks, badges...), newest kept (ServerSafety.cpp has the same).
const kMaxStaffLog = 3000;
// Promo codes the official account makes (like GUTSTOBER2026 for 1000 Bolts): everyone can use
// each one once, between its start and end (src/server/Server.cpp has the same rules).
const kPromoMaxBolts = 1000000, kMaxPromos = 500;
const PROMO_NAME = /^[A-Z0-9]{3,30}$/;
// Ban appeals (ServerSafety.cpp has the same): a banned account can send staff one short
// "please unban me" note per ban; a new one only once staff have answered (or the ban changed).
const kAppealLength = 500;
// What's left of a deleted account (account.delete): the name everyone sees on its games and items.
const kDeletedName = 'Deleted user';
// Support tickets (ServerSupport.cpp has the same): anyone, even someone who can't log in,
// can ask staff for help. A few open at once per device, and a few a day.
const kMaxTickets = 2000, kOpenTickets = 3, kTicketsPerDay = 5, kTicketLength = 1000, kResetHours = 24;
const TICKET_TOPICS = ['password', 'account', 'underage', 'privacy', 'copyright', 'other'];   // (underage: a parent or someone else says an account belongs to someone under 18; privacy: see/fix/delete/copy my data or opt out; copyright: a takedown notice, website/copyright.html)
const KIND_TITLE = (a) => ({ tshirt: 'T-shirt', devproduct: 'product', gamepass: 'pass' })[a.kind] || a.kind;
const REPORT_KINDS = ['user', 'game', 'item', 'message', 'group', 'comment', 'forum', 'art', 'paste', 'course', 'video', 'stream', 'audio', 'calendar'];   // audio: "sound" or "sound:comment" (audio.js); video: "video" or "video:comment" (videos.js); art: "piece" or "piece:comment" (art.js)
REPORT_KINDS.push('image', 'board');   // image.js, boards.js
// Comments under games (ServerSocial.cpp has the same): the newest kMaxComments are kept.
const kMaxComments = 500, kCommentLength = 200, kCommentCooldown = 15, kCommentsPage = 20;
// Trades (ServerItems.cpp has the same): a trade nobody answers expires after kTradeExpiry.
// Every finished trade (accepted, declined, cancelled, expired, or one that couldn't happen)
// goes in both people's Past trades, kept for kKeepPastTrades (at most kMaxPastTrades in all),
// kPastTradesPage to a page. Only the two people in a trade can see it.
const kTradeExpiry = 30 * 86400, kKeepPastTrades = 365 * 86400, kMaxPastTrades = 50000, kPastTradesPage = 20;
const TRADE_DONE = ['accepted', 'declined', 'cancelled', 'expired', 'failed'];
// Screenshots on a game's page (ServerItems.cpp has the same): up to kMaxShots pictures,
// .png, .jpg or .webp, up to kShotSize each. Like thumbnails, they're the creator's own pictures.
const kMaxShots = 5, kShotSize = 2 << 20;
const webpFile = (d) => d.length > 12 && [0x52, 0x49, 0x46, 0x46].every((v, i) => d[i] === v) && [0x57, 0x45, 0x42, 0x50].every((v, i) => d[8 + i] === v);
const pictureType = (d) => (pngSize(d) ? 'png' : jpgFile(d) ? 'jpg' : webpFile(d) ? 'webp' : '');
// Connected apps: "Log in with Guts&Bolts" for partner apps (OAuth 2.0, the authorization code kind).
//   1. The app sends you to /api/oauth/authorize?client_id=...&redirect_uri=...&state=..., which
//      opens the website's Connect page (website/app/app.js pages.connect).
//   2. You press Approve: the website sends you back to the app with a one-time code.
//   3. The app swaps the code (with its client secret) for an access token: POST /api/oauth/token.
//   4. With the token it asks who you are: GET /api/oauth/userinfo gives your user number,
//      username and avatar picture (/avatar/<user number>.png). Nothing else.
//   5. If the app asked for the Studio permissions (scope=studio.read / studio.write) and you
//      approved them, it can also use your Studio's AI tools at /mcp (worker/mcp.js), while your
//      Studio is open and you've ticked "Allow connected apps to use AI tools". Never publishing.
// worker/index.js turns those web addresses into the connect.* requests below. Each app's
// secret is made on the Staff page (the official account only); the server keeps only its hash.
// (src/server/ServerConnect.cpp has the same apps and rules.)
export const CONNECT_APPS = {
  lyreto: { name: 'Lyreto', site: 'https://lyreto.com', redirects: ['https://lyreto.com/api/connections/gutsandbolts/callback'],
    scopes: ['identify', 'studio.read', 'studio.write'] },   // what this app may ask for
  // ContentForge (the video maker you download from G&B) is a desktop app, so it can't keep a secret:
  // it links with a code instead (device: true, worker/connect-device.js), and has no return address.
  contentforge: { name: 'ContentForge', site: 'https://gutsandbolts.net/products/contentforge', redirects: [], device: true,
    scopes: ['identify', 'videos.upload'] },
};
// What an app can ask for (the "scope" on /api/oauth/authorize, space-separated). Every token has
// "identify". The words are what the Connect page shows. (Which Studio tools each one opens: worker/mcp-policy.js.)
export const CONNECT_SCOPES = {
  identify: 'See your username, user number and a picture of your avatar',
  'studio.read': 'Look at the game open in your Studio: its objects, scripts, output, errors and screenshots',
  'studio.write': 'Change the game open in your Studio: add, change and delete things, write scripts, run playtests, undo',
  'videos.upload': 'Upload videos to G&B Videos for you (they get the same checks as videos you upload on the website)',
};
// The scopes asked for, checked: { scopes } (always with 'identify', in CONNECT_SCOPES order) or { bad }.
export function connectScopes(app, text) {
  const asked = String(text || '').split(/[\s,+]+/).filter(Boolean);
  if (asked.length > 10) return { bad: 'That app asked for too many permissions.' };
  for (const s of asked) {
    if (!Object.hasOwn(CONNECT_SCOPES, s)) return { bad: 'There\'s no permission called "' + s.slice(0, 40) + '".' };
    if (!(app.scopes || ['identify']).includes(s)) return { bad: app.name + ' isn\'t allowed to ask for "' + s + '".' };
  }
  return { scopes: Object.keys(CONNECT_SCOPES).filter((s) => s === 'identify' || asked.includes(s)) };
}
// A token's scopes (tokens from before scopes existed are "identify" only).
export const tokenScopes = (tok) => (tok && Array.isArray(tok.scopes) && tok.scopes.length ? tok.scopes : ['identify']);
const kConnectCodeLife = 300;              // the one-time code: 5 minutes to swap it
const kConnectTokenLife = 365 * 86400;     // an access token: a year, or until you disconnect the app
const kMaxAvatarPicture = 256 << 10, kAvatarPictureSide = 512;
// The requests that come from an app's server, not a signed-in person, so they aren't signed.
export const CONNECT_OPEN = new Set(['connect.token', 'connect.userinfo', 'connect.avatarPicture', 'connect.revoke', 'connect.tokenInfo',
  'connect.deviceStart', 'connect.videoStart']);   // (the last two: linking with a code, worker/connect-device.js)
// The forum (ServerForum.cpp has the same boards and limits). Boards are fixed; anyone can
// read, signed-up players post, staff pin, lock and delete. Each thread keeps its posts, oldest first.
const FORUM_BOARDS = [
  { id: 'news', name: 'News & Announcements', about: 'Updates from the Guts&Bolts team.', staffOnly: true },
  { id: 'help', name: 'Help', about: 'Stuck? Ask how to do something in Guts&Bolts.' },
  { id: 'scripting', name: 'Scripting Helpers', about: 'Lua questions, scripts that won\'t work, and cool code.' },
  { id: 'building', name: 'Building & Studio', about: 'Tips, tricks and things you built in Studio.' },
  { id: 'games', name: 'Game Ads', about: 'Show off a game you made and get people playing it.' },
  { id: 'trading', name: 'Trading', about: 'Find people to trade Limiteds with.' },
  { id: 'offtopic', name: 'Off Topic', about: 'Anything else. Keep it friendly.' },
];
const kForumTitle = 80, kForumText = 3000, kForumPage = 20, kMaxForumPosts = 500, kMaxBoardThreads = 1000;
const kThreadCooldown = 60, kReplyCooldown = 15;
// Emoji reactions on forum posts and chat messages (ServerForum.cpp / ServerSocial.cpp have the
// same list). Only these, so nobody can stuff words or links into a "reaction". After them come
// the Guts&Bolts emojis people earn on the Assembly Line (EMOJI_IDS in cosmetics.js, like 'emo-bolt'):
// only someone who earned one can add it.
export const REACTIONS = ['👍', '❤️', '😂', '😮', '😢', '🔥', '🎉', '👀'];
const kMaxReactors = 500;   // people per emoji on one post or message
// {emoji: [account ids]} -> [{emoji, count, mine}] in REACTIONS order, then the earned emojis (empty ones left out).
export function reactionList(reacts, meId) {
  const out = [];
  for (const e of [...REACTIONS, ...EMOJI_IDS]) {
    const who = reacts && Array.isArray(reacts[e]) ? reacts[e] : [];
    if (who.length) out.push({ emoji: e, count: who.length, mine: !!meId && who.includes(meId) });
  }
  return out;
}
// Turns `emoji` on or off for `meId` in holder.reacts. Returns an error, or '' when it worked.
// `earned`: they earned that Guts&Bolts emoji (anyone can take back one they already put on).
export function toggleReaction(holder, emoji, meId, earned = false) {
  const custom = EMOJI_IDS.includes(emoji);
  if (!REACTIONS.includes(emoji) && !custom) return 'Pick one of the reactions.';
  const reacts = holder.reacts && typeof holder.reacts === 'object' ? holder.reacts : {};
  const who = Array.isArray(reacts[emoji]) ? reacts[emoji] : [];
  const i = who.indexOf(meId);
  if (custom && i < 0 && !earned) return 'Earn that emoji on the Assembly Line first.';
  if (i >= 0) who.splice(i, 1);
  else { if (who.length >= kMaxReactors) return 'That reaction is full.'; who.push(meId); }
  if (who.length) reacts[emoji] = who; else delete reacts[emoji];
  if (Object.keys(reacts).length) holder.reacts = reacts; else delete holder.reacts;
  return '';
}
// The forum's card view: a short plain-words preview of the first post, and its first picture.
const MEDIA_TOKEN = /\[media:(https:\/\/[^\s\]]+)\]/i;
export function forumPreview(text) {
  const plain = String(text || '').replace(/```[\s\S]*?```/g, ' [code] ').replace(/\[media:[^\]]*\]/gi, ' ').replace(/\s+/g, ' ').trim();
  return plain.length > 220 ? plain.slice(0, 217).trimEnd() + '…' : plain;
}
export function forumImage(text) { const m = MEDIA_TOKEN.exec(String(text || '')); return m ? m[1] : ''; }
const forumScore = (th) => Object.values(th.votes || {}).reduce((n, v) => n + (v > 0 ? 1 : v < 0 ? -1 : 0), 0);
// "Hot": votes and replies count, newer threads win ties (like Reddit's).
const forumHot = (th) => { const s = forumScore(th) + Math.min(th.posts.length - 1, 50) / 5; return Math.sign(s) * Math.log10(Math.max(Math.abs(s), 1)) + th.at / 45000; };
// Player badges (ServerSocial.cpp has the same list): earned automatically, checked
// whenever a profile is looked at. `need` says how to get one.
const PLAYER_BADGES = [
  { key: 'creator', name: 'Creator', need: 'Publish a game.' },
  { key: 'builder', name: 'Builder', need: 'Get 100 visits on your games.' },
  { key: 'architect', name: 'Architect', need: 'Get 1,000 visits on your games.' },
  { key: 'friendly', name: 'Friendly', need: 'Have 20 friends.' },
  { key: 'collector', name: 'Collector', need: 'Own 10 things from the catalog.' },
  { key: 'oldtimer', name: 'Old Timer', need: 'Be a member for a year.' },
];
const PRIVACY = ['everyone', 'friends', 'nobody'];                   // ServerFriends.cpp
const kGroupFee = 50, kMaxOwned = 5, kMaxJoined = 50, kWallSize = 200, kPostCooldown = 10;
// Group ranks (ServerGroups.cpp has the same). Each rank has a level (higher = more in
// charge) and permissions: shout, manage (let people in, remove people, delete wall posts,
// change the group's about), ranks (change people's ranks), games (put your games in the
// group), funds (see the group's Bolts and pay people) and channels (make, change and
// delete the group's chat channels, and mute people: group-channels.js). The Owner can do everything.
const GROUP_PERMS = ['shout', 'manage', 'ranks', 'games', 'funds', 'channels'];
const kMaxRanks = 10, kGroupLedger = 500;
const defaultRanks = () => [
  { id: 'Owner', name: 'Owner', level: 255, perms: GROUP_PERMS.slice() },
  { id: 'Admin', name: 'Admin', level: 200, perms: ['shout', 'manage', 'games', 'channels'] },
  { id: 'Member', name: 'Member', level: 1, perms: [] },
];
const kMaxWrongPasswords = 5, kLockoutSeconds = 600;

// Step 3 of the risk check (worker/shield.js does steps 1 and 2): the slow, expensive requests
// get their own limits, per IP and per account (src/server/ServerShield.cpp has the same).
//   op: [per account, per IP, seconds]
// Only requests that worked count, except GUESSES (where every wrong guess counts, so nobody
// can try passwords or codes over and over). Accounts less than a day old get half. Staff have
// no limit. The IP numbers are bigger because a school or a house shares one IP between lots of people.
export const COSTLY = {
  'account.signup':      [3, 20, 3600],
  'account.recover.start':  [10, 30, 3600],   // recovery keys: every try counts (GUESSES)
  'account.recover.finish': [10, 30, 3600],
  'account.recoveryKey.set': [6, 20, 3600],
  'account.salt':        [30, 120, 600],   // (the first half of logging in)
  'account.login':       [20, 60, 600],    // (wrong passwords also lock the account for a while)
  'account.forgot':      [3, 10, 3600],    // these send an email
  'account.email':       [5, 15, 3600],
  'account.reset':       [10, 30, 3600],
  'account.emailVerify': [10, 30, 600],
  'account.password':    [10, 30, 3600],
  'support.send':        [5, 15, 3600],
  'upload':              [30, 90, 3600],   // (unverified creators also have kDailyUploadsUnverified a day)
  'update':              [60, 180, 3600],  // publishing a game
  'thumb.set':           [30, 90, 600],
  'icon.set':            [30, 90, 600],
  'shots.add':           [30, 90, 600],
  'buy':                 [60, 180, 600],
  'gift.buy':            [30, 90, 600],
  'resale.buy':          [30, 90, 600],
  'product.buy':         [120, 360, 600],  // (games can sell lots of small things)
  'auction.bid':         [60, 180, 600],
  'servers.buyPrivate':  [10, 30, 600],
  'trade.send':          [30, 90, 600],
  'report.send':         [20, 60, 600],
  'message.send':        [60, 180, 600],
  'party.create':        [10, 30, 600],
  'party.invite':        [30, 90, 600],
  'party.send':          [60, 180, 600],
  'team.create':         [5, 15, 600],
  'team.join':           [20, 60, 600],
  'team.poll':           [1500, 3000, 600],
  'team.push':           [600, 1200, 600],
  'team.snapshot':       [60, 180, 600],
  'party.game':          [20, 60, 600],
  'comments.post':       [30, 90, 600],
  'forum.post':          [10, 30, 600],
  'forum.reply':         [30, 90, 600],
  'forum.react':         [240, 720, 600],
  'forum.vote':          [240, 720, 600],
  'forum.pollVote':      [240, 720, 600],
  'groups.pollVote':     [240, 720, 600],
  'party.react':         [240, 720, 600],
  'ai.preferences.update': [10, 30, 600],
  'ai.content.eligibility.update': [60, 180, 600],
  'ai.sessions.create': [20, 40, 600],
  'ai.sessions.delete': [30, 60, 600],
  'ai.memory.create': [30, 60, 600],
  'ai.memory.update': [60, 120, 600],
  'ai.memory.delete': [60, 120, 600],
  'chat.translate':      [400, 1200, 600],  // (a busy game's chat, read in another language)
  'groups.create':       [5, 15, 3600],
  'bolts.redeem':        [20, 60, 600],    // (so nobody can guess promo codes over and over)
  'roadmap.suggest':     [5, 15, 3600],
  'roadmap.vote':        [120, 360, 600],
  'gamelog.post':        [10, 30, 3600],
  'events.claim':        [20, 60, 600],
};
const GUESSES = new Set(['account.salt', 'account.login', 'account.reset', 'account.emailVerify', 'bolts.redeem',
  'account.recover.start', 'account.recover.finish', 'account.recoveryKey.set']);
// The apps' connection (/ws) can send this many requests every 10 seconds (games sending
// messages and saving data use it too, so it's roomy). More gets "slow down" answers.
const kWsRequestsPer10s = 600;
const kRenameCost = 1000;   // Bolts to change your username
const kDefaultMax = 12, kMostPlayers = 30, kHostedEach = 3, kJoinWait = 15, kHostSilence = 90, kPipeSilence = 120;
// Paid private servers (ServerRelay.cpp has the same): a game's creator can charge Bolts for a
// private server. Buying one lasts 30 days (buy again to add 30 more); friends join free with its code.
const kPrivateDays = 30, kMaxPrivatePrice = 10000;
// When a host leaves, the players left behind get kMoveWait seconds to move to a new server
// (one of them hosts it), and each would-be new host gets kHeirWait seconds to start it.
const kMoveWait = 90, kHeirWait = 12;
// Game server machines (GutsAndBoltsGameServer): how many games each runs at once, and how long
// a player waits for one to start a game before hosting it themselves.
const kPoolMost = 50, kPoolStartWait = 25;
// DataStores: names and keys up to 100 letters, values up to 256 KB of JSON, 100,000 keys a game.
const kDataName = 100, kDataValue = 256 * 1024, kDataKeys = 100000;
// MessagingService (msgOp): messages between the running servers of one game. Kept in
// memory for a short while; each server asks for new ones about once a second.
// (ServerData.cpp has the same rules.)
const kMsgTopic = 80;            // topic names: 1-80 letters
const kMsgSize = 1024;           // one message, as JSON (bytes)
const kMsgKeep = 30;             // seconds a message waits to be picked up
const kMsgKept = 500;            // messages kept per game at most
const kMsgPerPoll = 200;         // handed out per msg.poll
const kMsgBase = 150, kMsgPerPlayer = 60;   // sends a minute per server: 150 + 60 for each player in it
const kStaffName = 'Guts';
Object.assign(COSTLY, ART_COSTLY);   // art.js
Object.assign(COSTLY, AUDIO_COSTLY);   // audio.js
Object.assign(COSTLY, PASTE_COSTLY);   // paste.js
Object.assign(COSTLY, FEEDBACK_COSTLY);   // game-feedback.js
Object.assign(COSTLY, SUB_COSTLY);   // creator-subs.js
Object.assign(COSTLY, JOB_COSTLY);   // jobs.js
Object.assign(COSTLY, CALENDAR_COSTLY);   // calendar.js
Object.assign(COSTLY, JAM_COSTLY);   // jams.js
for (const c of [MISSIONS_COSTLY, TOURNEY_COSTLY, WATCH_COSTLY, SPACE_COSTLY, CON_COSTLY]) Object.assign(COSTLY, c);   // missions.js, tournaments.js, watch-parties.js, personal-spaces.js, convention.js
Object.assign(COSTLY, DISCOVER_COSTLY);   // discover.js
Object.assign(COSTLY, SEARCH_COSTLY);   // sitesearch.js
Object.assign(COSTLY, GROUP_PAGE_COSTLY);   // group-pages.js
Object.assign(COSTLY, CHANNEL_COSTLY);   // group-channels.js
Object.assign(COSTLY, PRESS_COSTLY);   // press.js
Object.assign(COSTLY, IMAGE_COSTLY);   // image.js
Object.assign(COSTLY, BOARDS_COSTLY);   // boards.js
Object.assign(COSTLY, LEVELS_COSTLY);   // levels.js
Object.assign(COSTLY, LINE_COSTLY);   // assembly-line.js
Object.assign(COSTLY, COSMETICS_COSTLY);   // cosmetics.js
Object.assign(COSTLY, VIDEO_COSTLY);   // videos.js
Object.assign(COSTLY, STREAM_COSTLY);   // streams.js
Object.assign(COSTLY, ACADEMY_COSTLY);   // academy.js
Object.assign(COSTLY, EXPERIMENTS_COSTLY);   // experiments.js
Object.assign(COSTLY, JOURNEYS_COSTLY);   // journeys.js
Object.assign(COSTLY, SHARE_COSTLY);   // sharelinks.js
Object.assign(COSTLY, DASHBOARD_COSTLY);   // creator-dashboard.js
const LOOK_ONLY = new Set(['forum.boards', 'forum.list', 'forum.thread', 'forum.search', 'pass.list', 'pass.owned', 'list', 'asset.info', 'items.worn', 'item.copies', 'profile', 'profile.inventory', 'people.list', 'users.search', 'groups.list', 'groups.get', 'servers.list', 'stats', 'thumb.get', 'icon.get', 'updates.list', 'comments.list', 'shots.get', 'roadmap.get', 'game.leaderboards', 'gamelog.list', 'events.list']);
const UPDATE_TAGS = ['Engine', 'Studio', 'Website', 'Player', 'Server', 'Fix'];
// Email codes (adding an email, forgot password, two-step login).
const kCodeMinutes = 15, kCodeTries = 5, kMailGap = 60, kMailsPerDay = 8;
const isEmail = (e) => typeof e === 'string' && e.length <= 254 && /^[^\s@<>"]{1,64}@[^\s@<>"]{1,190}\.[^\s@<>"]{2,}$/.test(e);
function maskEmail(e) {
  if (!e) return '';
  const [name, host] = e.split('@');
  return (name.length <= 2 ? name[0] + '*' : name[0] + '*'.repeat(Math.min(6, name.length - 2)) + name[name.length - 1]) + '@' + host;
}
function sixDigits() { return String(crypto.getRandomValues(new Uint32Array(1))[0] % 1000000).padStart(6, '0'); }

// Who can play a game: everyone, the creator's friends, or only the creator.
const ACCESS = ['public', 'friends', 'testers', 'private'];
// Genres a game can pick (up to 3), so people can find the kind of game they like.
const GENRES = ['Adventure', 'Obby', 'Fighting', 'Horror', 'Roleplay', 'Simulator', 'Tycoon', 'Racing', 'Sports',
  'Shooter', 'Puzzle', 'Survival', 'Comedy', 'Building', 'Sandbox', 'Showcase', 'Town and City', 'Destruction'];
// How well liked a game is, for sorting: likes out of votes, pulled towards 50% while there are few votes.
const ratingOf = (a) => ((a.likes || 0) + 1) / ((a.likes || 0) + (a.dislikes || 0) + 2);
// Library models' "Best rated" sort: the Wilson score (the lowest the real like rate is likely
// to be, 95% sure), so 1 vote at 100% doesn't beat 500 votes at 95%. Unrated models score 0.
// (src/server/ServerUtil.h has the same.)
function wilsonScore(up, down) {
  const n = up + down;
  if (n <= 0) return 0;
  const z = 1.96, p = up / n;
  return (p + z * z / (2 * n) - z * Math.sqrt((p * (1 - p) + z * z / (4 * n)) / n)) / (1 + z * z / n);
}
const rankOf = (a) => (a.kind === 'model' ? wilsonScore(a.likes || 0, a.dislikes || 0) : ratingOf(a));
const hasVotes = (k) => k === 'game' || k === 'model';   // thumbs up / down
const kMaxUsedModels = 2000;   // Library models someone has inserted (they can rate those), newest kept
// Gifts: buy a catalog item for a friend, with a short note. (src/server has the same rules.)
const kGiftNote = 100;
// Auctions: staff put an Exclusive item up for bids. The top `copies` bidders win it when time
// runs out. Your Bolts are held while you're winning; if someone outbids you, you get them back
// straight away. A bid in the last few minutes adds time, so nobody wins by bidding at the last
// second. The winning Bolts go to nobody (Guts&Bolts keeps them out of the game). (src/server has the same.)
const kAuctionMostCopies = 100, kAuctionMostHours = 720, kAuctionMostBid = 10000000;
const kAuctionExtend = 300;   // seconds: a late bid makes sure at least this much is left
// Guests (no account) can also play: download games, find and join servers (not chat, that's in the game).
export const GUEST_OK = new Set([...LOOK_ONLY, 'get', 'support.send', 'support.mine', 'servers.play', 'servers.private', 'relay.host', 'relay.join', 'product.pending', 'product.grant',
  'msg.publish', 'msg.poll', 'chat.translate', 'http.request',
  'mem.get', 'mem.set', 'mem.remove', 'mem.range', 'mem.qadd', 'mem.qread', 'mem.qremove']);
for (const op of [...IMAGE_LOOK_ONLY, ...BOARDS_LOOK_ONLY, ...LICENSE_LOOK_ONLY]) GUEST_OK.add(op);   // guests can look at public pictures and boards (image.js, boards.js)
for (const op of LEVELS_LOOK_ONLY) GUEST_OK.add(op);   // guests can read profile walls (levels.js)
for (const op of LINE_LOOK_ONLY) GUEST_OK.add(op);   // guests can look at the Assembly Line (assembly-line.js)
for (const op of [...ART_LOOK_ONLY, ...AUDIO_LOOK_ONLY, ...PASTE_LOOK_ONLY, ...LEADER_LOOK_ONLY, ...CALENDAR_LOOK_ONLY, ...GROUP_PAGE_LOOK_ONLY, ...PRESS_LOOK_ONLY, ...ACADEMY_LOOK_ONLY, ...VIDEO_LOOK_ONLY, ...STREAM_LOOK_ONLY]) GUEST_OK.add(op);   // guests can look at art (art.js)   // (product.*, msg.* and mem.*: guests can host games too; guests can't chat, but can read it)
for (const op of JAM_LOOK_ONLY) GUEST_OK.add(op);   // jams.js (anyone can look at a jam)
for (const op of [...TOURNEY_LOOK_ONLY, ...SPACE_LOOK_ONLY, ...CON_LOOK_ONLY]) GUEST_OK.add(op);   // tournaments.js, personal-spaces.js, convention.js
for (const op of [...SUB_LOOK_ONLY, ...JOB_LOOK_ONLY]) GUEST_OK.add(op);   // creator-subs.js, jobs.js (anyone can look)
for (const op of DISCOVER_LOOK_ONLY) GUEST_OK.add(op);   // discover.js (Game of the Day, gems, game lists)
for (const op of SEARCH_LOOK_ONLY) GUEST_OK.add(op);   // sitesearch.js (the search box)
for (const op of EXPERIMENTS_GUEST_OK) GUEST_OK.add(op);   // experiments.js (guests host games too)
for (const op of SHARE_GUEST_OK) GUEST_OK.add(op);   // sharelinks.js (anyone can open a link)
for (const op of DASHBOARD_GUEST_OK) GUEST_OK.add(op);   // creator-dashboard.js (page views count for guests too)

// In-game chat translation: each player's app asks for the lines that were said in another
// language, and Cloudflare's translator (Workers AI, the "AI" binding) turns them into theirs.
// The chat filter runs on what comes back too, so a translation can't sneak a bad word in.
// (src/server has no translator: it only answers when both languages are the same.)
export const TRANSLATE_LANGS = new Set(['en', 'es', 'fr', 'de', 'it', 'pt', 'nl', 'sv', 'da', 'no', 'fi', 'pl', 'cs', 'sk', 'hu', 'ro',
  'bg', 'el', 'ru', 'uk', 'tr', 'ar', 'he', 'fa', 'hi', 'bn', 'id', 'ms', 'vi', 'th', 'tl', 'zh', 'ja', 'ko']);
const kTranslateModel = '@cf/meta/m2m100-1.2b';
const kTranslateCache = 3000;   // recent translations kept, so ten people reading one line cost one translation

// Assets have plain numbers counting up, like Roblox's asset IDs (1, 2, 3...). New ones
// use the number as their ID; older ones ("decal-1a2b3c4d5e") got a number too and
// answer to both, so games that already use the old IDs keep working.
// (src/server has the same.)
class AssetMap extends Map {
  constructor() { super(); this.byNum = new Map(); }
  set(id, a) { if (a && a.num) this.byNum.set(String(a.num), id); return super.set(id, a); }
  resolve(id) { id = String(id ?? ''); return super.has(id) ? id : (this.byNum.get(id) || id); }
  get(id) { return super.get(this.resolve(id)); }
  has(id) { return super.has(this.resolve(id)); }
  delete(id) { return super.delete(this.resolve(id)); }
}

// --- helpers ---------------------------------------------------------------------
const now = () => Math.floor(Date.now() / 1000);
const utcDay = (t) => new Date(t * 1000).toISOString().slice(0, 10);
const lower = (s) => String(s).replace(/[A-Z]/g, (c) => c.toLowerCase());
const upper = (s) => String(s).replace(/[a-z]/g, (c) => c.toUpperCase());
const isHex = (s, min, max) => typeof s === 'string' && s.length >= min && s.length <= max && /^[0-9a-fA-F]*$/.test(s);
const fail = (error) => ({ ok: false, error });
const okay = (extra) => Object.assign({ ok: true }, extra || {});
const enc = new TextEncoder();
const hexOf = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
const randomHex = (n) => hexOf(crypto.getRandomValues(new Uint8Array(n)));
const str = (args, k) => (typeof args[k] === 'string' ? args[k] : '');
const num = (args, k) => (typeof args[k] === 'number' && isFinite(args[k]) ? Math.trunc(args[k]) : 0);
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));

// Online::cleanText: drop control characters, cap the length (in UTF-8 bytes), trim.
function cleanText(s, maxLen, allowNewlines = false) {
  let out = '', bytes = 0;
  for (const ch of String(s || '')) {
    const c = ch.codePointAt(0);
    let keep = '';
    if (ch === '\n' && allowNewlines) keep = '\n';
    else if (c >= 32 && c !== 127) keep = ch;
    if (!keep) continue;
    const b = enc.encode(keep).length;
    if (bytes + b > maxLen) break;
    out += keep; bytes += b;
    if (bytes >= maxLen) break;
  }
  return out.replace(/^[ \n]+|[ \n]+$/g, '');
}

function usernameProblem(name, official = false) {
  if (name.length < 3) return 'Usernames need at least 3 characters.';
  if (name.length > 20) return 'Usernames can be at most 20 characters.';
  if (!/^[A-Za-z0-9_]*$/.test(name)) return 'Usernames can only have letters, numbers and _.';
  if ((name.match(/_/g) || []).length > 1) return 'Usernames can have only one _.';
  if (name[0] === '_' || name[name.length - 1] === '_') return 'Usernames can\'t start or end with _.';
  if (/^[0-9]+$/.test(name)) return 'Usernames can\'t be only numbers.';
  const l = lower(name.replace(/_/g, ''));
  if (l === 'guts') return official ? '' : 'That username belongs to Guts&Bolts staff.';
  if (['admin', 'administrator', 'staff', 'moderator', 'mod', 'gutsandbolts', 'gutsbolts', 'official', 'system',
    'server', 'roblox', 'support', 'help'].includes(l)) return 'That username is reserved.';
  if (nameHasHateWord(name)) return 'That username isn\'t allowed.';
  return '';
}
// What people write for others to read goes through the text filter (textfilter.js).
export const say = (s, maxLen, allowNewlines = false) => filterText(cleanText(s, maxLen, allowNewlines));

// Lyreto (lyreto.com) is the chat app Guts&Bolts partners with: a game or a group can
// link its Lyreto server, and its page shows the link as a card (like Roblox does with Guilded).
// A link cleaned up to https://lyreto.com/..., '' for no link, or null when it isn't a Lyreto link.
export function lyretoLink(raw) {
  let s = String(raw || '').trim();
  if (!s) return '';
  if (s.length > 200) return null;
  if (!/^[a-z]+:\/\//i.test(s)) s = 'https://' + s;
  let u;
  try { u = new URL(s); } catch { return null; }
  if (u.protocol !== 'https:' && u.protocol !== 'http:') return null;
  if (u.username || u.password || u.port || !/^(www\.)?lyreto\.com$/i.test(u.hostname)) return null;
  const path = u.pathname.replace(/\/+$/, '');
  if (!/^(\/[A-Za-z0-9._~-]+)+$/.test(path)) return null;   // just lyreto.com isn't anyone's server
  if (u.search && !/^\?[A-Za-z0-9._~=&-]{1,100}$/.test(u.search)) return null;
  return 'https://lyreto.com' + path + u.search;
}
// Lyreto's invite pages say what server they're for in their preview tags (og:title and so on,
// the same ones chat apps use for link previews). This reads them into the card shown on the page.
export function lyretoCardFrom(page) {
  const tag = (prop) => {
    for (const m of String(page).matchAll(/<meta\s[^>]*>/gi)) {
      const t = m[0], name = /(?:property|name)\s*=\s*["']([^"']+)["']/i.exec(t), content = /content\s*=\s*["']([^"']*)["']/i.exec(t);
      if (name && content && name[1].toLowerCase() === prop) return content[1];
    }
    return '';
  };
  const unescape = (x) => x.replace(/&(amp|lt|gt|quot|#39|apos);/g, (_, e) => ({ amp: '&', lt: '<', gt: '>', quot: '"', '#39': "'", apos: "'" })[e]);
  const title = say(unescape(tag('og:title')), 100), description = say(unescape(tag('og:description')), 300);
  let image = unescape(tag('og:image'));
  try { const u = new URL(image); image = u.protocol === 'https:' && /(^|\.)lyreto\.com$/i.test(u.hostname) ? u.href : ''; } catch { image = ''; }
  return title ? { title, description, image } : null;
}
const nameIsReserved = (name) => lower(name).replace(/[ _.]/g, '') === lower(kStaffName);

function makeCode() {
  const letters = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
  return Array.from(crypto.getRandomValues(new Uint8Array(6)), (b) => letters[b % 32]).join('');
}

// --- crypto (the same Monocypher as the apps, as WebAssembly) ----------------------
let wasm = null;
function crypt() {
  if (!wasm) wasm = new WebAssembly.Instance(wasmModule, {}).exports;
  return wasm;
}
const unhex = (s) => {
  const out = new Uint8Array(s.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(s.substr(i * 2, 2), 16);
  return out;
};
function verify(idHex, message, sigHex) {
  if (!isHex(idHex, 64, 64) || !isHex(sigHex, 128, 128)) return false;
  const w = crypt(), msg = enc.encode(message);
  const m = new Uint8Array(w.memory.buffer, w.buf(), w.bufSize());
  if (msg.length > m.length - 128) return false;
  m.set(unhex(idHex), 0); m.set(unhex(sigHex), 32); m.set(msg, 128);
  return w.check(msg.length) === 0;
}
function hashHex(text) {
  const w = crypt(), data = enc.encode(text);
  const m = new Uint8Array(w.memory.buffer, w.buf(), w.bufSize());
  m.set(data, 128);
  w.hash(data.length);
  return hexOf(new Uint8Array(w.memory.buffer, w.buf() + 64, 32));
}

// --- Authenticator apps (TOTP, RFC 6238): a 6-digit code that changes every 30 seconds,
// made from a secret shared once with the app (as a QR code / text). src/core/Totp.h
// does exactly the same for the C++ server.
function sha1(bytes) {
  const ml = bytes.length, words = ((ml + 8) >> 6) + 1, w = new Uint32Array(words * 16);
  for (let i = 0; i < ml; i++) w[i >> 2] |= bytes[i] << (24 - (i % 4) * 8);
  w[ml >> 2] |= 0x80 << (24 - (ml % 4) * 8);
  w[words * 16 - 1] = ml * 8;
  let h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE, h3 = 0x10325476, h4 = 0xC3D2E1F0;
  const x = new Uint32Array(80);
  for (let b = 0; b < words * 16; b += 16) {
    for (let i = 0; i < 16; i++) x[i] = w[b + i];
    for (let i = 16; i < 80; i++) { const v = x[i - 3] ^ x[i - 8] ^ x[i - 14] ^ x[i - 16]; x[i] = (v << 1) | (v >>> 31); }
    let a = h0, bb = h1, c = h2, d = h3, e = h4;
    for (let i = 0; i < 80; i++) {
      const f = i < 20 ? (bb & c) | (~bb & d) : i < 40 ? bb ^ c ^ d : i < 60 ? (bb & c) | (bb & d) | (c & d) : bb ^ c ^ d;
      const k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
      const t = (((a << 5) | (a >>> 27)) + f + e + k + x[i]) >>> 0;
      e = d; d = c; c = (bb << 30) | (bb >>> 2); bb = a; a = t;
    }
    h0 = (h0 + a) >>> 0; h1 = (h1 + bb) >>> 0; h2 = (h2 + c) >>> 0; h3 = (h3 + d) >>> 0; h4 = (h4 + e) >>> 0;
  }
  const out = new Uint8Array(20);
  [h0, h1, h2, h3, h4].forEach((v, i) => { out[i * 4] = v >>> 24; out[i * 4 + 1] = (v >>> 16) & 255; out[i * 4 + 2] = (v >>> 8) & 255; out[i * 4 + 3] = v & 255; });
  return out;
}
function hmacSha1(key, msg) {
  if (key.length > 64) key = sha1(key);
  const k = new Uint8Array(64); k.set(key);
  const inner = new Uint8Array(64 + msg.length), outer = new Uint8Array(84);
  for (let i = 0; i < 64; i++) { inner[i] = k[i] ^ 0x36; outer[i] = k[i] ^ 0x5c; }
  inner.set(msg, 64);
  outer.set(sha1(inner), 64);
  return sha1(outer);
}
const B32 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ234567';
function base32(bytes) {
  let bits = 0, val = 0, out = '';
  for (const b of bytes) { val = (val << 8) | b; bits += 8; while (bits >= 5) { out += B32[(val >>> (bits - 5)) & 31]; bits -= 5; } }
  if (bits > 0) out += B32[(val << (5 - bits)) & 31];
  return out;
}
function unbase32(text) {
  let bits = 0, val = 0; const out = [];
  for (const ch of String(text).toUpperCase().replace(/[^A-Z2-7]/g, '')) {
    val = (val << 5) | B32.indexOf(ch); bits += 5;
    if (bits >= 8) { out.push((val >>> (bits - 8)) & 255); bits -= 8; }
  }
  return new Uint8Array(out);
}
function totpCode(secret, step) {
  const msg = new Uint8Array(8);
  let s = step;
  for (let i = 7; i >= 0; i--) { msg[i] = s & 255; s = Math.floor(s / 256); }
  const h = hmacSha1(unbase32(secret), msg), o = h[19] & 15;
  const bin = ((h[o] & 127) << 24) | (h[o + 1] << 16) | (h[o + 2] << 8) | h[o + 3];
  return String(bin % 1000000).padStart(6, '0');
}
// The 30-second step the code belongs to (one step early or late is fine: clocks drift), or -1.
function totpCheck(secret, code, t, lastStep = -1) {
  code = String(code || '').replace(/\s/g, '');
  if (!/^[0-9]{6}$/.test(code)) return -1;
  const step = Math.floor(t / 30);
  for (const d of [0, -1, 1]) if (step + d > lastStep && totpCode(secret, step + d) === code) return step + d;
  return -1;
}

// The Verified Hat: everyone who confirms their email gets one (an original
// Guts&Bolts cap with our blue check, not a copy of anything). Server.cpp makes the same one.
const VERIFIED_HAT_ID = 'item-verified-hat';
const HEADLESS_HEAD_ID = 'item-headless-head';
// Gutstober: Guts&Bolts' Halloween month (all of October). Things made for it, like
// the Pumpkin hat, are timed items: they go off sale when it ends (midnight UTC,
// November 1st).
// Which items those are goes by asset ID, never by name: anyone can call their own
// upload "Pumpkin". (src/server/Server.cpp has the same list.)
export const GUTSTOBER_ITEMS = new Set([
  'hat-95db253c1f',   // the Pumpkin hat (asset ID 24)
]);
function gutstoberEnd(t) {
  const d = new Date(t * 1000);
  return Date.UTC(d.getUTCFullYear(), 10, 1) / 1000;
}
const VERIFIED_HAT = {
  format: 'gbaccessory', version: 1, kind: 'hat',
  node: { id: 1, name: 'VerifiedHat', kind: 'Model', pos: [0, 2.66, 0], rot: [0, 0, 0], size: [1, 1, 1], children: [
    { id: 2, name: 'Crown', kind: 'Part', shape: 'Sphere', pos: [0, 0.02, -0.02], rot: [0, 0, 0], size: [0.8, 0.5, 0.8], color: [0.1, 0.13, 0.2], material: 'Fabric', anchored: true, canCollide: false },
    { id: 3, name: 'Brim', kind: 'Part', shape: 'Cube', pos: [0, -0.06, 0.42], rot: [-8, 0, 0], size: [0.62, 0.04, 0.36], color: [0.1, 0.13, 0.2], material: 'Fabric', anchored: true, canCollide: false },
    { id: 4, name: 'Badge', kind: 'Part', shape: 'Cylinder', pos: [0, 0.08, 0.36], rot: [72, 0, 0], size: [0.24, 0.04, 0.24], color: [0.16, 0.55, 1.0], material: 'SmoothPlastic', anchored: true, canCollide: false },
    { id: 5, name: 'CheckShort', kind: 'Part', shape: 'Cube', pos: [-0.035, 0.065, 0.385], rot: [72, 0, 45], size: [0.035, 0.08, 0.02], color: [1, 1, 1], material: 'SmoothPlastic', anchored: true, canCollide: false },
    { id: 6, name: 'CheckLong', kind: 'Part', shape: 'Cube', pos: [0.03, 0.085, 0.38], rot: [72, 0, -40], size: [0.035, 0.15, 0.02], color: [1, 1, 1], material: 'SmoothPlastic', anchored: true, canCollide: false },
  ] },
};

// nlohmann::json::dump(): keys sorted, no spaces (what signatures are made over).
function canon(v) {
  if (Array.isArray(v)) return '[' + v.map(canon).join(',') + ']';
  if (v && typeof v === 'object') return '{' + Object.keys(v).sort().map((k) => JSON.stringify(k) + ':' + canon(v[k])).join(',') + '}';
  if (typeof v === 'number') return Number.isInteger(v) ? String(v) : JSON.stringify(v);
  return JSON.stringify(v === undefined ? null : v);
}
const requestText = (op, account, time, nonce, args) => 'gb-req:' + op + '\n' + account + '\n' + time + '\n' + nonce + '\n' + canon(args);
const grantMessage = (key, accountId) => 'gb-badge:' + key + ':' + accountId;
// Boltworks Club tiers, best first: Overclocked, Turbo, then plain Boltworks Club.
const CLUB_TIERS = ['obc', 'tbc', 'bwc'];

function grantValid(official, key, accountId, sig) {
  if (!official || typeof sig !== 'string') return false;
  if (!sig.startsWith('s:')) return verify(official, grantMessage(key, accountId), sig);
  if (key !== 'verified' && key !== 'partner') return false;   // the only badges Staff members can give
  const a = sig.indexOf(':', 2), b = a < 0 ? -1 : sig.indexOf(':', a + 1);
  if (b < 0) return false;
  const staffId = sig.slice(2, a), staffSig = sig.slice(a + 1, b), grantSig = sig.slice(b + 1);
  return verify(official, grantMessage('staff', staffId), staffSig) && verify(staffId, grantMessage(key, accountId), grantSig);
}

// base64 <-> bytes (uploads)
function b64ToBytes(s) {
  const bin = atob(String(s).replace(/[\r\n ]/g, ''));
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}
function bytesToB64(bytes) {
  let s = '';
  for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
  return btoa(s);
}
const CHUNK = 1 << 20;   // files are stored in 1 MB pieces (SQLite rows are at most 2 MB)

// Fyxa and your uploads (the Terms of Service, section 6 and 11, say the same):
//   * training: ON for signed-up accounts unless they turn it off in Settings (opt-out, Script's
//     choice on 2026-11-09). Guests are never included.
//   * reference (Fyxa looking things up in your uploads): OFF until you turn it on (opt-in).
// Either way an upload only counts once it's public, passed moderation, its creator said they own the
// rights, and staff approved that. Nothing is trained yet: there's no training pipeline.
const FYXA_AI_POLICY_VERSION = '2026-11-09-v2';
const FYXA_AI_NOTICE_VERSION = '2026-11-09-v2';

// A quick fingerprint of some text (FNV-1a): has a built-in item's file changed?
function fnv(text) {
  let h = 0x811c9dc5;
  for (let i = 0; i < text.length; i++) { h ^= text.charCodeAt(i); h = Math.imul(h, 0x01000193) >>> 0; }
  return h.toString(16);
}
// What a saved row holds, in short (two different hashes and the length): flush only writes an
// asset whose row would change. Cloudflare counts every row written, and the server starting up
// (which happens many times a day when nobody's on) used to write every built-in item again.
function rowSig(text) {
  let a = 0x811c9dc5, b = 0x9747b28c;
  for (let i = 0; i < text.length; i++) {
    const c = text.charCodeAt(i);
    a = Math.imul(a ^ c, 0x01000193);
    b = Math.imul(b ^ c, 0x5bd1e995); b ^= b >>> 15;
  }
  return (a >>> 0).toString(36) + '.' + (b >>> 0).toString(36) + '.' + text.length;
}

// --- the server -------------------------------------------------------------------
export class GbServerObject extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    this.ctx = ctx;
    this.env = env;
    this.sql = ctx.storage.sql;
    this.recoveryChallenges = installRecoveryChallengeStore(ctx.storage);
    this.sql.exec(`CREATE TABLE IF NOT EXISTS users (id TEXT PRIMARY KEY, data TEXT NOT NULL);
      CREATE TABLE IF NOT EXISTS assets (id TEXT PRIMARY KEY, data TEXT NOT NULL);
      CREATE TABLE IF NOT EXISTS groups (id TEXT PRIMARY KEY, data TEXT NOT NULL);
      CREATE TABLE IF NOT EXISTS forum (id TEXT PRIMARY KEY, data TEXT NOT NULL);
      CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
      CREATE TABLE IF NOT EXISTS files (id TEXT NOT NULL, part INTEGER NOT NULL, data BLOB NOT NULL, PRIMARY KEY (id, part));
      CREATE TABLE IF NOT EXISTS nonces (key TEXT PRIMARY KEY, time INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS gamedata (game TEXT NOT NULL, store TEXT NOT NULL, key TEXT NOT NULL, value TEXT NOT NULL,
        updated INTEGER NOT NULL, PRIMARY KEY (game, store, key));
      CREATE TABLE IF NOT EXISTS pasttrades (id TEXT PRIMARY KEY, a TEXT NOT NULL, b TEXT NOT NULL, at INTEGER NOT NULL, data TEXT NOT NULL);
      CREATE INDEX IF NOT EXISTS pasttrades_a ON pasttrades (a, at);
      CREATE INDEX IF NOT EXISTS pasttrades_b ON pasttrades (b, at);
      CREATE INDEX IF NOT EXISTS pasttrades_at ON pasttrades (at);
      CREATE TABLE IF NOT EXISTS supabase_outbox (id TEXT PRIMARY KEY, table_name TEXT NOT NULL, payload TEXT NOT NULL, created INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS supabase_outbox_created ON supabase_outbox (created);
      CREATE TABLE IF NOT EXISTS ai_training_preferences (
        account_id TEXT PRIMARY KEY, training_enabled INTEGER NOT NULL DEFAULT 0, reference_enabled INTEGER NOT NULL DEFAULT 0,
        policy_version TEXT NOT NULL, notice_version TEXT NOT NULL, consent_method TEXT NOT NULL,
        updated_at INTEGER NOT NULL, effective_at INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS ai_content_eligibility (
        content_id TEXT PRIMARY KEY, owner_id TEXT NOT NULL, content_type TEXT NOT NULL,
        training_choice INTEGER NOT NULL DEFAULT 0, reference_choice INTEGER NOT NULL DEFAULT 0,
        rights_attested INTEGER NOT NULL DEFAULT 0, rights_status TEXT NOT NULL DEFAULT 'unverified',
        privacy_status TEXT NOT NULL, training_eligible INTEGER NOT NULL DEFAULT 0, reference_eligible INTEGER NOT NULL DEFAULT 0,
        training_exclusion_reason TEXT NOT NULL DEFAULT 'not_configured', reference_exclusion_reason TEXT NOT NULL DEFAULT 'not_configured',
        policy_version TEXT NOT NULL, updated_at INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS ai_content_owner ON ai_content_eligibility (owner_id, updated_at);
      CREATE TABLE IF NOT EXISTS ai_training_audit (
        id TEXT PRIMARY KEY, account_id TEXT NOT NULL, content_id TEXT, event_type TEXT NOT NULL, details TEXT NOT NULL, created_at INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS ai_training_audit_account ON ai_training_audit (account_id, created_at);
      CREATE TABLE IF NOT EXISTS ai_learning_signals (
        id TEXT PRIMARY KEY, account_id TEXT NOT NULL, provider TEXT NOT NULL, model TEXT NOT NULL,
        category TEXT NOT NULL, tool_summary TEXT NOT NULL, tool_failures INTEGER NOT NULL DEFAULT 0,
        quality_label TEXT NOT NULL DEFAULT 'awaiting_feedback', feedback_rating INTEGER,
        feedback_reason TEXT NOT NULL DEFAULT '', created_at INTEGER NOT NULL, feedback_at INTEGER);
      CREATE INDEX IF NOT EXISTS ai_learning_account_created ON ai_learning_signals (account_id, created_at);
      CREATE INDEX IF NOT EXISTS ai_learning_quality ON ai_learning_signals (quality_label, created_at);
      CREATE TABLE IF NOT EXISTS ai_dataset_screenings (
        content_id TEXT PRIMARY KEY, owner_id TEXT NOT NULL, source_revision TEXT NOT NULL,
        result_json TEXT NOT NULL, scanned_at INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS ai_dataset_screenings_owner ON ai_dataset_screenings (owner_id, scanned_at);
      CREATE TABLE IF NOT EXISTS ai_sessions (
        id TEXT PRIMARY KEY, account_id TEXT NOT NULL, project_id TEXT, title TEXT NOT NULL,
        status TEXT NOT NULL DEFAULT 'active', created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS ai_sessions_account_updated ON ai_sessions (account_id, updated_at);
      CREATE INDEX IF NOT EXISTS ai_sessions_project ON ai_sessions (account_id, project_id, updated_at);
      CREATE TABLE IF NOT EXISTS ai_memories (
        id TEXT PRIMARY KEY, account_id TEXT NOT NULL, project_id TEXT, memory_type TEXT NOT NULL,
        content TEXT NOT NULL, tags TEXT NOT NULL DEFAULT '[]', importance INTEGER NOT NULL DEFAULT 3,
        source_session_id TEXT, created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS ai_memories_account_updated ON ai_memories (account_id, updated_at);
      CREATE INDEX IF NOT EXISTS ai_memories_project_type ON ai_memories (account_id, project_id, memory_type, importance);
      CREATE TABLE IF NOT EXISTS ai_memory_audit (
        id TEXT PRIMARY KEY, account_id TEXT NOT NULL, event_type TEXT NOT NULL,
        resource_type TEXT NOT NULL, resource_id TEXT NOT NULL, details TEXT NOT NULL, created_at INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS ai_memory_audit_account ON ai_memory_audit (account_id, created_at);
      CREATE TABLE IF NOT EXISTS ai_moderation_cases (
        id TEXT PRIMARY KEY, fingerprint TEXT NOT NULL UNIQUE, source_type TEXT NOT NULL, source_id TEXT NOT NULL,
        author_id TEXT NOT NULL, categories TEXT NOT NULL, severity TEXT NOT NULL, scanner TEXT NOT NULL,
        excerpt TEXT NOT NULL, status TEXT NOT NULL DEFAULT 'open', created_at INTEGER NOT NULL,
        reviewed_by TEXT, reviewed_at INTEGER, outcome TEXT, staff_note TEXT,
        occurrences INTEGER NOT NULL DEFAULT 1, last_seen_at INTEGER NOT NULL DEFAULT 0);
      CREATE INDEX IF NOT EXISTS ai_moderation_status_created ON ai_moderation_cases (status, created_at);
      CREATE INDEX IF NOT EXISTS ai_moderation_author_created ON ai_moderation_cases (author_id, created_at);`);
    // Upgrade Durable Object databases created before repeat-occurrence tracking.
    try { this.sql.exec('ALTER TABLE ai_moderation_cases ADD COLUMN occurrences INTEGER NOT NULL DEFAULT 1'); } catch { /* already present */ }
    try { this.sql.exec('ALTER TABLE ai_moderation_cases ADD COLUMN last_seen_at INTEGER NOT NULL DEFAULT 0'); } catch { /* already present */ }
    this.sql.exec('UPDATE ai_moderation_cases SET last_seen_at = created_at WHERE last_seen_at = 0');
    this.aiTrackedContent = new Set();
    for (const r of this.sql.exec('SELECT content_id FROM ai_content_eligibility')) this.aiTrackedContent.add(r.content_id);
    this.backgroundTasks = new Set();
    this.secretsInit();   // games' secrets for web requests (game-web.js)
    this.chatsInit();     // calls and the Lyreto gateway (chats.js)
    this.official = lower(env.OFFICIAL || '');
    this.name = env.SERVER_NAME || 'Guts&Bolts';
    this.users = new Map(); this.assets = new AssetMap(); this.groups = new Map(); this.forum = new Map();
    // What changed and needs writing (set up first: loading can already change things).
    this.dirty = { users: new Set(), assets: new Set(), groups: new Set(), forum: new Set(), ids: false, trades: false, updates: false, reports: false, staffLog: false, tickets: false, connect: false, promos: false, roadmap: false, events: false };
    for (const r of this.sql.exec('SELECT id, data FROM users')) this.users.set(r.id, JSON.parse(r.data));
    this.assetRows = new Map();   // asset id -> rowSig of its saved row (see flush)
    for (const r of this.sql.exec('SELECT id, data FROM assets')) {
      this.assetRows.set(r.id, rowSig(r.data));
      const a = JSON.parse(r.data);
      if (alwaysFree(a.kind)) a.price = 0;   // decals and audio are always free now
      this.assets.set(r.id, a);
    }
    this.aiEligibilityFingerprint = new Map();
    for (const id of this.aiTrackedContent) {
      const asset = this.assets.get(id);
      if (asset) this.aiEligibilityFingerprint.set(id, this.aiAssetFingerprint(asset));
    }
    for (const r of this.sql.exec('SELECT id, data FROM groups')) this.groups.set(r.id, JSON.parse(r.data));
    for (const r of this.sql.exec('SELECT id, data FROM forum')) this.forum.set(r.id, JSON.parse(r.data));
    this.trades = this.getMeta('trades', []);   // trade offers between players (limited items)
    // Past trades started being kept for good with the "Paper Trail" update: the finished
    // trades the server still had then (the last month's) go in too.
    for (const x of this.trades) if (TRADE_DONE.includes(x.status)) this.keepPastTrade(x, true);
    this.posted = this.getMeta('updates', []);  // updates staff posted on the website (the rest are in updates.js)
    this.reports = this.getMeta('reports', []);  // what players reported, for staff to look at (newest last)
    this.staffLog = this.getMeta('stafflog', []);   // what staff did, newest last
    this.tickets = this.getMeta('tickets', []);   // support tickets (like "I forgot my password"), newest last
    // Ticket resets used to keep the 6-digit code in the ticket as plain text. They don't need one any
    // more (the reset only works on the device that sent the ticket, which signs every request), so
    // any code left over from before is wiped. The reset itself still works, by ticket (account.reset).
    for (const tk of this.tickets) if (tk.code) { delete tk.code; this.dirty.tickets = true; }
    // Promo codes: { code, bolts, start, end (0 = never), made, by, uses, stopped }, newest last.
    // Who used one is kept on their account (u.promos), so each person can use it once.
    this.promos = this.getMeta('promos', []);
    this.roadmap = new Roadmap(this.getMeta('roadmap', {}), builtInItems(BUILT_IN_ROADMAP));   // the public roadmap and ideas (roadmap.js)
    this.events = new Events(this.getMeta('events', []));   // timed events with a free item (extras.js)
    // Connected apps: { secrets: {app: {hash, at}}, codes: [{hash, account, app, redirect, at}],
    // tokens: [{hash, account, app, at, expires}], pictures: {account: when its avatar picture was saved} }
    this.connect = Object.assign({ secrets: {}, codes: [], tokens: [], pictures: {}, devices: [] }, this.getMeta('connect', {}));
    const ids = this.getMeta('ids', { next: 2, taken: [] });
    this.nextUserId = Math.max(2, ids.next || 2);
    this.nextAssetNum = Math.max(1, ids.asset || 1);
    this.takenNames = new Set(ids.taken || []);
    for (const u of this.users.values()) {
      this.claimOfficial(u);
      if (u.userId > 0) { this.nextUserId = Math.max(this.nextUserId, u.userId + 1); this.takenNames.add(lower(u.username)); }
    }
    this.takenNames.add('guts');
    // Guts follows everyone (like Builderman did on old Roblox).
    for (const u of this.users.values()) this.gutsFollows(u);
    this.addExampleGames();
    this.addVerifiedHat();
    this.addHeadlessHead();
    this.addStarterEmotes();
    this.addEventItems(christmas2026Text);
    this.addEventItems(bodyBundlesText);   // (made by tools/make_body_bundles.py)
    this.addEventItems(meshCatalogText);   // hairs, hats, accessories and gear (tools/make_mesh_catalog.py)
    this.addEventItems(wardrobeText);   // hairstyles, hats and accessories (tools/make_wardrobe_items.py)
    this.addEventItems(newYear2027Text);   // New Year 2027 hats, accessories and clothes (tools/make_new_year_2027.py)
    this.timeGutstoberItems();
    this.numberAssets();
    for (const a of this.assets.values()) this.syncSearch(a);   // (the first time: every asset goes to search)
    for (const u of this.users.values()) if (u.emailVerified && !u.owned.includes(VERIFIED_HAT_ID)) { this.giveVerifiedHat(u); this.saveUser(u); }
    // Keys made by "forgot password": they sign for the account they reset.
    this.aliases = new Map();
    for (const u of this.users.values()) for (const k of u.keys || []) this.aliases.set(k, u.id);
    // Emails to send once the request is done (see sendMail).
    this.outbox = [];
    // Lyreto links whose preview card still needs fetching: [kind, id] (see fetchLyretoCards).
    this.lyretoQueue = [];
    // Live pings to send through Supabase Realtime once the request is done (see sendLivePings):
    // { topic, event }. They carry no data, only "look again", so a lost one costs nothing.
    this.livePings = [];
    this.activeSeen = new Set();   // who was already counted active today (active.js), so each counts once
    this.activeForget = [];   // deleted accounts whose active days Supabase should drop
    this.canMail = !!(((env.BREVO_API_KEY || env.RESEND_API_KEY) && env.MAIL_FROM) || env.MAIL_DEBUG);
    this.mailLast = null;   // how the last email went: { at, to, ok, error } (for the Staff page)
    this.failedLogins = new Map();
    this.lastPost = new Map();
    this.costly = new Map();   // "op|ip:..." or "op|acct:..." -> { start, n } (Step 3's counters, in memory)
    // The relay (in memory: a restart closes every game, like the C++ server).
    this.conns = new Map();      // conn id -> { ws, mode, account, session, ticket, peer, since, lastActive, closing }
    // (owner: whose server it is, for private ones a game server machine runs; host otherwise)
    this.sessions = new Map();   // session id -> { id, game, title, host, owner, code, priv, max, created, control, players:Set, dedicated }
    // Game server machines: control connection id -> { account, slots, starting: Map(what -> when asked) }
    // (what: a game id for a public server, "code:K7PQ2M" for a private one, "moved:<old session>" for
    // one taking over from a host who left)
    this.pools = new Map();
    // Servers whose host left: old session id -> { game, title, priv, code, owner, max, members:[accounts], heir, heirSince,
    // newId, until, machineUntil } (machineUntil: a game server machine is starting the new one until then)
    this.moved = new Map();
    this.sweepTimer = null;
    // MessagingService: game id -> { seq, list: [{ n, topic, message, sent }] }, and who sent
    // when ("account\ngame" -> [times]) for the rate limit. In memory, like the relay.
    this.msgs = new Map();
    this.msgSent = new Map();
    // MemoryStoreService: game id -> MemoryStore (memorystore.js). In memory too.
    this.memory = new Map();
    this.takedownsAtStart();   // games the owner asked to take down (game-takedown.js; once each)
  }

  getMeta(key, fallback) {
    for (const r of this.sql.exec('SELECT value FROM meta WHERE key = ?', key)) return JSON.parse(r.value);
    return fallback;
  }

  // Save what a request changed (called once at the end of each request).
  flush() {
    for (const id of this.dirty.users) {
      const u = this.users.get(id);
      if (u) this.sql.exec('INSERT OR REPLACE INTO users (id, data) VALUES (?, ?)', id, JSON.stringify(u));
    }
    for (const id of this.dirty.assets) {
      const a = this.assets.get(id);
      if (a) {
        const data = JSON.stringify(a), sig = rowSig(data);
        if (this.assetRows.get(id) === sig) continue;   // (the same as what's saved: nothing to write)
        this.sql.exec('INSERT OR REPLACE INTO assets (id, data) VALUES (?, ?)', id, data);
        this.assetRows.set(id, sig);
      } else if (this.assetRows.has(id)) {
        this.sql.exec('DELETE FROM assets WHERE id = ?', id);
        this.assetRows.delete(id);
      }
    }
    for (const id of this.dirty.groups) {
      const g = this.groups.get(id);
      if (g) this.sql.exec('INSERT OR REPLACE INTO groups (id, data) VALUES (?, ?)', id, JSON.stringify(g));
      else this.sql.exec('DELETE FROM groups WHERE id = ?', id);
    }
    for (const id of this.dirty.forum) {
      const th = this.forum.get(id);
      if (th) this.sql.exec('INSERT OR REPLACE INTO forum (id, data) VALUES (?, ?)', id, JSON.stringify(th));
      else this.sql.exec('DELETE FROM forum WHERE id = ?', id);
    }
    if (this.dirty.trades) {
      this.trades = this.trades.filter((x) => x.status === 'open' || now() - x.updated < 30 * 86400).slice(-3000);
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'trades', JSON.stringify(this.trades));
    }
    if (this.dirty.ids) {
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'ids',
        JSON.stringify({ next: this.nextUserId, taken: [...this.takenNames], asset: this.nextAssetNum }));
    }
    if (this.dirty.updates)
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'updates', JSON.stringify(this.posted));
    if (this.dirty.reports) {
      // Keep every open report, and only the newest closed ones.
      if (this.reports.length > kMaxReports) {
        const extra = this.reports.length - kMaxReports;
        let dropped = 0;
        this.reports = this.reports.filter((x) => x.status === 'open' || dropped++ >= extra);
      }
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'reports', JSON.stringify(this.reports));
    }
    if (this.dirty.tickets) {
      // Keep every open ticket, and only the newest closed ones.
      if (this.tickets.length > kMaxTickets) {
        const extra = this.tickets.length - kMaxTickets;
        let dropped = 0;
        this.tickets = this.tickets.filter((x) => x.status === 'open' || dropped++ >= extra);
      }
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'tickets', JSON.stringify(this.tickets));
    }
    if (this.dirty.promos)
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'promos', JSON.stringify(this.promos));
    if (this.dirty.roadmap)
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'roadmap', JSON.stringify(this.roadmap));
    if (this.dirty.connect)
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'connect', JSON.stringify(this.connect));
    if (this.dirty.events)
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'events', JSON.stringify(this.events));
    if (this.dirty.staffLog) {
      if (this.staffLog.length > kMaxStaffLog) this.staffLog.splice(0, this.staffLog.length - kMaxStaffLog);
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'stafflog', JSON.stringify(this.staffLog));
    }
    this.dirty = { users: new Set(), assets: new Set(), groups: new Set(), forum: new Set(), ids: false, trades: false, updates: false, reports: false, staffLog: false, tickets: false, connect: false, promos: false, roadmap: false, events: false };
  }
  // --- Limited items: numbered copies (a.copies = [{ serial, owner, price }]) ---
  copiesOf(u) {   // every tradeable Limited U copy this account holds
    const out = [];
    for (const a of this.assets.values())
      if (a.limited && limitedTypeOf(a) === 'limited_u') for (const c of a.copies || []) if (c.owner === u.id) out.push({ id: a.id, name: a.name, kind: a.kind, serial: c.serial, price: c.price || 0 });
    return out;
  }
  // A trade is over: it goes in both people's Past trades, with the names of the people and
  // items as they were then (so it still reads right if an item is deleted later).
  finishTrade(tr, status, t = now()) {
    tr.status = status;
    tr.updated = t;
    this.dirty.trades = true;
    this.keepPastTrade(tr);
  }
  keepPastTrade(tr, onlyIfNew = false) {
    const nameOf = (id) => { const u = this.users.get(id); return u ? u.name : '?'; };
    const label = (l) => (l || []).map((i) => { const a = this.assets.get(i.id); return { id: i.id, serial: i.serial, name: a ? a.name : '(gone)', kind: a ? a.kind : '' }; });
    const rec = { id: tr.id, from: tr.from, to: tr.to, fromName: nameOf(tr.from), toName: nameOf(tr.to), give: label(tr.give), get: label(tr.get),
      status: tr.status, created: tr.created, finished: tr.updated };
    this.sql.exec((onlyIfNew ? 'INSERT OR IGNORE' : 'INSERT OR REPLACE') + ' INTO pasttrades (id, a, b, at, data) VALUES (?, ?, ?, ?, ?)',
      tr.id, tr.from, tr.to, tr.updated || 0, JSON.stringify(rec));
    if (onlyIfNew) return;
    this.sql.exec('DELETE FROM pasttrades WHERE at < ?', now() - kKeepPastTrades);
    this.sql.exec('DELETE FROM pasttrades WHERE id IN (SELECT id FROM pasttrades ORDER BY at DESC LIMIT -1 OFFSET ?)', kMaxPastTrades);
  }
  // Open trades nobody answered in kTradeExpiry run out (the one who sent it is told).
  expireTrades(t = now()) {
    for (const x of this.trades)
      if (x.status === 'open' && t - (x.created || 0) >= kTradeExpiry) {
        this.finishTrade(x, 'expired', t);
        const to = this.users.get(x.to);
        this.notify(this.users.get(x.from), 'trade', 'Your trade with ' + (to ? to.name : 'someone') + ' expired: nobody answered it in 30 days.', x.id);
      }
  }
  // After copies change hands: `owned` (what you can wear) follows the copies you hold.
  syncOwned(u, a) {
    const has = (a.copies || []).some((c) => c.owner === u.id);
    if (has && !u.owned.includes(a.id)) u.owned.push(a.id);
    if (!has && a.creator !== u.id) {
      u.owned = u.owned.filter((x) => x !== a.id);
      if (u.avatar && Array.isArray(u.avatar.wearing)) u.avatar.wearing = u.avatar.wearing.filter((x) => x !== a.id && !x.startsWith(a.id + '-'));
    }
    this.saveUser(u);
  }
  limitedJson(a) {   // what the catalog shows about a limited
    if (!a.limited) return undefined;
    const listed = (a.copies || []).filter((c) => c.price > 0);
    return { stock: a.stock, sold: a.sales, left: Math.max(0, a.stock - a.sales),
      resellers: listed.length, lowest: listed.length ? Math.min(...listed.map((c) => c.price)) : 0 };
  }
  saveUser(...us) { for (const u of us) if (u) this.dirty.users.add(u.id); }
  // The bell: tell someone something happened (a friend request, a sale, an upload checked...).
  // kind says what (the apps pick an icon and a page from it), id is what it's about.
  notify(u, kind, text, id = '') {
    if (!u || u.userId === 0) return;
    if (isMuted(u, kind)) return;   // they switched this kind off in Settings (notify-prefs.js)
    const at = now();
    const note = { id: randomHex(12), kind, text, about: id, at, read: false };
    u.notes = [note, ...(u.notes || [])].slice(0, kMaxNotes);
    this.saveUser(u);
    this.livePing(u);
    const archiveMessage = ({
      ticket: 'A new support ticket was submitted.',
      support: 'There is an update to your support ticket.',
      appeal: 'There is an update to an account appeal.',
      gift: 'You received a gift notification.',
      comment: 'Someone commented on an item you own.',
      roadmap: 'Staff reviewed your roadmap idea.',
    })[kind] || String(note.text);
    this.queueSupabaseEvent('gb_notifications', {
      id: note.id, account_id: u.id, kind: note.kind, message: archiveMessage.slice(0, 500),
      about: note.about || '', created_at: new Date(at * 1000).toISOString(), read_at: null,
    });
  }
  // Wishlist alerts: an item got cheaper, or came back on sale, so everyone who has it in
  // their favourites (Catalog > My Favorites) gets a bell note. Only for items they can
  // still see, and not the person who made the change. (src/server/ServerItems.cpp too.)
  wishlistAlert(a, before, by) {
    if (this.isOffsale(a)) return;
    const price = a.price || 0;
    const backOnSale = before.offsale, cheaper = price < before.price;
    if (!backOnSale && !cheaper) return;
    const cost = price > 0 ? price + ' Bolts' : 'free';
    const text = backOnSale ? a.name + ' from your favourites is back on sale (' + cost + ')!'
      : price > 0 ? a.name + ' from your favourites dropped from ' + before.price + ' to ' + price + ' Bolts!'
      : a.name + ' from your favourites is free now!';
    let sent = 0;
    for (const u of this.users.values()) {
      if (sent >= kMaxWishlistAlerts) break;
      if (u.id === by.id || !(u.itemFavorites || []).includes(a.id) || (u.owned || []).includes(a.id)) continue;
      if (!this.canPlay(a, u)) continue;
      this.notify(u, 'wishlist', text, a.id);
      sent++;
    }
  }
  // Game update alerts: a game's creator posted an update note (gamelog.post), so everyone
  // who favourited the game (following it) gets a bell note that opens the game's page.
  // Not the person who posted it, only people who can still see the game.
  // (src/server/ServerExtras.cpp gameUpdateAlert has the same rules.)
  gameUpdateAlert(a, title, by) {
    const text = a.name + ' has a new update: ' + title;
    let sent = 0;
    for (const u of this.users.values()) {
      if (sent >= kMaxGameUpdateAlerts) break;
      if (u.id === by.id || !(u.favorites || []).includes(a.id)) continue;
      if (!this.canPlay(a, u)) continue;
      this.notify(u, 'gameupdate', text, a.id);
      sent++;
    }
  }
  queueSupabaseEvent(table, row) {
    if (!this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return;
    if (!SUPABASE_TABLES.has(table)) return;
    // Events are kept once (the first wins); rows that are "the latest value" (a leaderboard
    // score, a search entry) replace what's waiting, so only the newest one is sent.
    this.sql.exec((SUPABASE_UPSERT.has(table) ? 'INSERT OR REPLACE' : 'INSERT OR IGNORE') +
      ' INTO supabase_outbox (id, table_name, payload, created) VALUES (?, ?, ?, ?)',
      table + ':' + row.id, table, JSON.stringify(row), now());
    this.scheduleSupabaseFlush(1000);
  }
  scheduleSupabaseFlush(delayMs) {
    const schedule = (async () => {
      const target = Date.now() + delayMs;
      const current = await this.ctx.storage.getAlarm();
      if (current === null || current > target) await this.ctx.storage.setAlarm(target);
    })();
    if (typeof this.ctx.waitUntil === 'function') this.ctx.waitUntil(schedule);
    else schedule.catch(() => {});
  }
  // A score in an OrderedDataStore, for the game page's leaderboards. Keys are often a
  // player's user number ("Player_12", "12"), so their name goes with it. Only public games'
  // boards are sent (private games keep theirs to themselves); null removes the entry.
  recordLeaderboard(asset, store, key, value) {
    if (!asset || asset.kind !== 'game' || asset.access === 'private' || asset.review) return;
    const score = typeof value === 'number' && Number.isFinite(value) ? value : null;
    const m = /^(?:[A-Za-z]{1,20}_?)?(\d{1,10})$/.exec(key);
    const player = m ? this.findUserId(Number(m[1])) : null;
    this.queueSupabaseEvent('gb_leaderboard_scores', {
      id: asset.id + '|' + store + '|' + key, game_id: asset.id, store: store.slice(0, 100), entry_key: key.slice(0, 100),
      player_name: player && !player.banned ? player.name : filterText(key).slice(0, 40),
      player_user_id: player && !player.banned ? player.userId : null,
      score, updated_at: new Date(now() * 1000).toISOString(),
    });
  }
  // Friend activity (the home page's My Feed): "X is playing Y", "X made Y", "X earned a badge
  // in Y". Only public things, and a game played again within the hour isn't said twice.
  // Who sees it is checked when the feed is read (their "who can see what I'm doing" setting).
  recordFriendActivity(u, kind, a, extra = '') {
    if (!u || u.userId === 0 || u.banned || !a || a.review || a.exclusive || (a.access || 'public') !== 'public') return;
    if (kind === 'created' && a.kind !== 'game' && a.kind !== 'model' && !isCatalogItem(a.kind)) return;
    if (kind === 'playing') {
      const seen = this.feedPlays || (this.feedPlays = new Map()), key = u.id + '|' + a.id, t = now();
      if (t - (seen.get(key) || 0) < 3600) return;
      seen.set(key, t);
      if (seen.size > 5000) seen.delete(seen.keys().next().value);
    }
    this.queueSupabaseEvent('gb_friend_activity', { id: randomHex(12), account_id: u.id, kind, about_id: a.id,
      about_kind: String(a.kind || '').slice(0, 20), about_name: String(a.name || '').slice(0, 100),
      detail: String(extra || '').slice(0, 100), created_at: new Date(now() * 1000).toISOString() });
  }
  recordAuctionEvent(asset, eventType, actorName, amount = null) {
    const auction = asset && asset.auction;
    if (!auction) return;
    this.queueSupabaseEvent('gb_auction_events', {
      id: randomHex(12), auction_id: asset.id, asset_id: asset.id,
      asset_name: String(asset.name || 'Unknown item').slice(0, 120), event_type: eventType,
      actor_name: String(actorName || '').slice(0, 40),
      amount: Number.isFinite(amount) ? amount : null,
      current_high_bid: Math.max(0, ...(auction.bids || []).map((bid) => Number(bid.amount) || 0)),
      ends_at: Number.isFinite(auction.endsAt) ? new Date(auction.endsAt * 1000).toISOString() : null,
      created_at: new Date(now() * 1000).toISOString(),
    });
  }
  recordForumActivity(thread, boardName, eventType, actorName) {
    if (!thread) return;
    const board = FORUM_BOARDS.find((item) => item.id === thread.board);
    if (!board || board.staffOnly) return;
    this.queueSupabaseEvent('gb_forum_activity', {
      id: randomHex(12), thread_id: thread.id, board_id: thread.board,
      board_name: String(boardName || board.name).slice(0, 80),
      thread_title: String(thread.title || '').slice(0, 100), event_type: eventType,
      actor_name: String(actorName || '').slice(0, 40),
      post_excerpt: '', // Metadata-only: don't retain text after a post is deleted.
      created_at: new Date(now() * 1000).toISOString(),
    });
  }
  // Weekly active people (active.js): u did something of this kind today. Supabase gets a
  // salted hash, never the account id; the salt is made once and never leaves this server.
  activeWho(u) {
    let salt = this.activeSalt || this.getMeta('activeSalt', '');
    if (!salt) { salt = randomHex(32); this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'activeSalt', JSON.stringify(salt)); }
    this.activeSalt = salt;
    return hashHex('gb-active\n' + salt + '\n' + u.id).slice(0, 40);
  }
  markActive(u, kind) {
    if (!u || u.userId === 0 || u.banned || this.isOfficial(u)) return;
    if (!this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return;
    const day = utcDay(now()), key = day + '|' + kind + '|' + u.id;
    if (this.activeSeenDay !== day) { this.activeSeen.clear(); this.activeSeenDay = day; }
    if (this.activeSeen.has(key)) return;
    this.activeSeen.add(key);
    this.queueSupabaseEvent('gb_active_days', activeRow(this.activeWho(u), day, kind));
  }
  // A new account: its sign-up day, for the come-back numbers (same hash, same rules).
  markSignup(u) {
    if (!u || u.userId === 0 || u.banned || this.isOfficial(u)) return;
    if (!this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return;
    this.queueSupabaseEvent('gb_signup_days', signupRow(this.activeWho(u), utcDay(now())));
  }
  // Their account is being deleted: drop what's waiting to be sent, and ask Supabase to drop
  // the rest (sent after the request, see fetch).
  forgetActive(u) {
    const who = this.activeWho(u);
    this.sql.exec("DELETE FROM supabase_outbox WHERE table_name = 'gb_active_days' AND id LIKE ?", '%:' + who);
    this.sql.exec("DELETE FROM supabase_outbox WHERE table_name = 'gb_signup_days' AND id = ?", 'gb_signup_days:' + who);
    if (this.env.SUPABASE_URL && this.env.SUPABASE_SECRET_KEY) this.activeForget.push(who);
  }
  async sendActiveForgets() {
    while (this.activeForget.length) {
      try { await forgetSupabaseActive(this.env, this.activeForget[0]); this.activeForget.shift(); }
      catch { return; }   // (tried again after the next request)
    }
  }
  // Live updates (Supabase Realtime Broadcast). Each signed-up account has its own secret
  // topic name; the website listens on it and asks the server again when a ping comes.
  liveOn() { return !!(this.env.SUPABASE_URL && this.env.SUPABASE_SECRET_KEY && this.env.SUPABASE_PUBLISHABLE_KEY); }
  liveTopic(u) {
    if (!u.liveTopic) { u.liveTopic = 'gb-me-' + randomHex(16); this.saveUser(u); }
    return u.liveTopic;
  }
  livePing(u, event = 'me') {
    if (!u || u.userId === 0 || !this.liveOn()) return;
    this.queueLive(this.liveTopic(u), event);
  }
  queueLive(topic, event) {
    if (!this.liveOn() || this.livePings.some((p) => p.topic === topic && p.event === event)) return;
    if (this.livePings.length < 200) this.livePings.push({ topic, event });
  }
  async sendLivePings() {
    const messages = this.livePings.splice(0);
    if (!messages.length) return;
    try { await broadcastSupabase(this.env, messages); } catch { /* Pages still refresh on their own timers. */ }
  }
  hasSupabaseOutbox() {
    for (const row of this.sql.exec('SELECT id FROM supabase_outbox LIMIT 1')) return true;
    return false;
  }
  async flushSupabaseOutbox() {
    if (!this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return;
    const rows = [...this.sql.exec('SELECT id, table_name, payload FROM supabase_outbox ORDER BY created LIMIT 60')];
    if (!rows.length) return;
    const groups = new Map();
    for (const row of rows) {
      if (!groups.has(row.table_name)) groups.set(row.table_name, []);
      groups.get(row.table_name).push(row);
    }
    for (const [table, batch] of groups) {
      try {
        await insertSupabaseRows(this.env, table, batch.map((row) => JSON.parse(row.payload)));
        // (only if it wasn't replaced by a newer value while we were sending)
        for (const row of batch) this.sql.exec('DELETE FROM supabase_outbox WHERE id = ? AND payload = ?', row.id, row.payload);
        // Now the rows are there, tell open pages to look again.
        if (LIVE_FEEDS[table]) this.queueLive('gb-activity', LIVE_FEEDS[table]);
        if (table === 'gb_friend_activity') {   // their friends' and followers' feeds
          for (const row of batch) {
            const u = this.users.get(JSON.parse(row.payload).account_id);
            for (const id of u ? [...u.friends, ...(u.followers || [])].slice(0, 100) : []) this.livePing(this.users.get(id), 'feed');
          }
        }
      } catch {
        this.scheduleSupabaseFlush(60000);
        return;
      }
    }
    if (this.hasSupabaseOutbox()) this.scheduleSupabaseFlush(1000);
    await this.sendLivePings();
  }
  async alarm() { await this.flushSupabaseOutbox(); }
  // How many accounts there are, and how many people are online and in games right now.
  liveNumbers() {
    let online = 0, playing = 0;
    for (const u of this.users.values()) if (u.userId > 0 && now() - (u.lastSeen || 0) <= kOnlineFor) online++;
    for (const s of this.sessions.values()) playing += s.players ? s.players.size : 0;
    return { accounts: Math.max(0, this.nextUserId - 1), online, playing };
  }
  // Every few minutes, a reading for the Staff page's Numbers (Supabase keeps each day's biggest).
  async recordDailyNumbers() {
    const t = now();
    if (!this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY || t - (this.numbersAt || 0) < 300) return;
    this.numbersAt = t;
    const n = this.liveNumbers();
    try {
      await supabaseRpc(this.env, 'gb_record_daily', { p_day: new Date(t * 1000).toISOString().slice(0, 10),
        p_accounts: n.accounts, p_online: n.online, p_playing: n.playing });
    } catch { /* the next reading will do */ }
    if (t - (this.activeTrimmedAt || 0) >= 86400) {   // once a day: throw away old active days
      try { await supabaseRpc(this.env, 'gb_trim_active_days', { p_keep_days: ACTIVE_KEEP_DAYS }); this.activeTrimmedAt = t; }
      catch { /* tomorrow's will */ }
    }
  }
  // Answers that need something read from Supabase: the op checked who's asking and left
  // { supabase: {what} } in its answer; here we fetch it. Supabase being down never fails
  // the request: the page just gets nothing for that part.
  async supabaseFollowUp(answer) {
    const want = answer.supabase;
    delete answer.supabase;
    if (want.leaderboards) {
      answer.boards = [];
      try {
        const rows = await listSupabaseLeaderboards(this.env, want.leaderboards, 10);
        const boards = new Map();
        for (const row of Array.isArray(rows) ? rows : []) {
          if (!boards.has(row.store)) boards.set(row.store, { name: row.store, entries: [] });
          boards.get(row.store).entries.push({ rank: row.rank, name: row.player_name, userId: row.player_user_id || 0, score: row.score });
        }
        answer.boards = [...boards.values()].slice(0, 6);
      } catch { answer.unavailable = true; }
    }
    if (want.search && answer.asker) {
      try {
        const rows = await supabaseRpc(this.env, 'gb_search', { p_query: want.search.q, p_section: want.search.section, p_limit: 100 });
        const have = new Set((answer.assets || []).map((a) => a.id));
        const ids = (Array.isArray(rows) ? rows : []).map((row) => row.id).filter((id) => typeof id === 'string' && !have.has(id));
        if (ids.length) {
          const more = this.op('list', answer.asker, Object.assign({}, want.search.args, { query: '', ids, offset: 0, limit: 100 }));
          const byId = new Map((more.ok ? more.assets : []).map((a) => [a.id, a]));
          const extra = ids.map((id) => byId.get(id)).filter(Boolean);   // (best match first)
          answer.assets = [...answer.assets, ...extra].slice(0, Math.max(want.search.limit, answer.assets.length));
          answer.total += extra.length;
          answer.nearMatches = extra.length;
        }
      } catch { /* the plain search answer still stands */ }
    }
    if (want.feed && answer.asker) {
      try {
        const me = answer.asker;
        const rows = await listSupabaseFriendActivity(this.env, want.feed, 40);
        const items = [];
        for (const row of Array.isArray(rows) ? rows : []) {
          const u = this.users.get(row.account_id), a = this.assets.get(row.about_id);
          // (checked again now: blocked, banned, their privacy, and the thing still public)
          if (!u || u.banned || this.blocks(me, u) || !this.allows(this.privacyOf(u).status, me, u)) continue;
          if (!a || a.review || (a.access || 'public') !== 'public' || !this.canPlay(a, me)) continue;
          items.push({ activity: { kind: row.kind, id: a.id, num: a.num || 0, assetKind: a.kind, name: a.name, detail: row.detail || '' },
            at: Math.floor(Date.parse(row.created_at) / 1000) || 0,
            user: { id: u.id, userId: u.userId, name: u.name, verified: this.isVerified(u), club: this.clubOf(u), avatar: u.avatar || null } });
        }
        answer.feed = [...answer.feed, ...items].sort((x, y) => y.at - x.at).slice(0, 40);
      } catch { /* the posts alone still make a feed */ }
    }
    if (want.numbers) {
      try {
        const r = await supabaseRpc(this.env, 'gb_staff_numbers', { p_days: 60 });
        answer.days = Array.isArray(r && r.days) ? r.days : [];
        answer.topGames = (Array.isArray(r && r.topGames) ? r.topGames : []).map((g) => {
          const a = this.assets.get(g.game);
          return { id: g.game, num: a ? a.num || 0 : 0, name: a ? a.name : '(deleted)', plays: g.plays };
        });
      } catch { answer.unavailable = true; }
      // Weekly active people (active.js), counted from the hashed active days.
      answer.active = null;
      try { answer.active = await supabaseRpc(this.env, 'gb_active_numbers', {}); }
      catch { answer.activeUnavailable = true; }   // (the rest of the numbers still show)
      // Come-back numbers: of the people who signed up, how many did something 1, 7, 30 days later.
      answer.retention = null;
      try { answer.retention = await supabaseRpc(this.env, 'gb_retention_numbers', {}); }
      catch { answer.retentionUnavailable = true; }
    }
    if (want.playtimes) {
      answer.playtimes = null;
      try { answer.playtimes = await supabaseRpc(this.env, 'gb_creator_playtimes', { p_games: want.playtimes, p_days: 90 }); }
      catch { answer.unavailable = true; }
    }
    return answer;
  }
  saveAsset(a) {
    this.dirty.assets.add(a.id);
    const screening = [...this.sql.exec('SELECT source_revision FROM ai_dataset_screenings WHERE content_id = ?', a.id)][0];
    if (screening) {
      const latestVersion = a.versions && a.versions.length ? a.versions[a.versions.length - 1].v : 1;
      const revision = String(a.updated || a.created || 0) + ':' + String(a.size || 0) + ':' + String(latestVersion);
      if (screening.source_revision !== revision) this.sql.exec('DELETE FROM ai_dataset_screenings WHERE content_id = ?', a.id);
    }
    this.syncSearch(a);
    if (this.aiTrackedContent && this.aiTrackedContent.has(a.id)) {
      const fingerprint = this.aiAssetFingerprint(a);
      if (this.aiEligibilityFingerprint.get(a.id) !== fingerprint) {
        this.aiEligibilityFingerprint.set(a.id, fingerprint);
        const row = this.aiContentRow(a.id);
        if (row && row.owner_id !== a.creator && this.aiAccountUsesAi(a.creator))
          this.aiEnsureContentEligibility(a);
        else this.aiRecomputeContentEligibility(a.id);
      }
    } else if (this.aiAccountUsesAi(a.creator)) this.aiEnsureContentEligibility(a);
  }
  // Better search: keep each asset's searchable words in Supabase (gb_search_items). Only sent
  // when something searchable changed (a.searchSig remembers what was sent last).
  syncSearch(a) {
    if (!a || !this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return;
    const shown = !a.review && !a.exclusive && !a.promoOnly && (a.access || 'public') === 'public' && this.assets.get(a.id) === a;
    const creator = this.users.get(a.creator);
    const popularity = (a.plays || 0) + (a.sales || 0);
    const row = { id: a.id, section: a.kind === 'game' ? 'game' : isCatalogItem(a.kind) ? 'catalog' : String(a.kind || '').slice(0, 20),
      kind: String(a.kind || '').slice(0, 20), name: String(a.name || '').slice(0, 100), description: String(a.description || '').slice(0, 1000),
      genres: (a.genres || []).join(' ').slice(0, 200), creator_name: creator ? String(creator.name || '').slice(0, 40) : '',
      popularity, removed: !shown };
    // (popularity only counts when it doubles, so every play doesn't send it again)
    const sig = JSON.stringify([row.section, row.name, row.description, row.genres, row.creator_name, row.removed, Math.floor(Math.log2(1 + popularity))]);
    if (a.searchSig === sig) return;
    a.searchSig = sig;
    this.dirty.assets.add(a.id);
    this.queueSupabaseEvent('gb_search_items', Object.assign(row, { updated_at: new Date(now() * 1000).toISOString() }));
  }
  // Asset gone (deleted): take it out of search.
  unsearch(id) {
    if (!this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return;
    this.queueSupabaseEvent('gb_search_items', { id, section: '', kind: '', name: '', description: '', genres: '', creator_name: '',
      popularity: 0, removed: true, updated_at: new Date(now() * 1000).toISOString() });
  }
  // Creator stats: count something on a day (plays, sales, bolts earned), kept for 60 days.
  // Passes and products also count on their game, so a game's page adds them up.
  tally(a, field, n = 1) {
    if (!a || !n) return;
    const day = utcDay(now());
    a.days = a.days || {};
    const d = a.days[day] || (a.days[day] = {});
    d[field] = (d[field] || 0) + n;
    const keys = Object.keys(a.days).sort();
    while (keys.length > 60) delete a.days[keys.shift()];
    this.saveAsset(a);
    if ((a.kind === 'gamepass' || a.kind === 'devproduct') && field !== 'plays') this.tally(this.assets.get((a.meta || {}).game), field, n);
  }
  // Give every asset without one its number (oldest first), and never hand a number out twice.
  numberAssets() {
    for (const a of this.assets.values()) if (a.num) this.nextAssetNum = Math.max(this.nextAssetNum, a.num + 1);
    const todo = [...this.assets.values()].filter((a) => !a.num).sort((x, y) => (x.created || 0) - (y.created || 0) || (x.id < y.id ? -1 : 1));
    for (const a of todo) { a.num = this.nextAssetNum++; this.assets.set(a.id, a); this.saveAsset(a); }
    if (todo.length) this.dirty.ids = true;
  }
  saveGroup(g) { this.dirty.groups.add(g.id); }

  writeFile(id, bytes) {
    this.sql.exec('DELETE FROM files WHERE id = ?', id);
    for (let i = 0, part = 0; i < bytes.length || part === 0; i += CHUNK, part++)
      this.sql.exec('INSERT INTO files (id, part, data) VALUES (?, ?, ?)', id, part, bytes.subarray(i, i + CHUNK));
    return true;
  }
  // --- Version history (games and creations: CREATION_KINDS): a.versions = [{ v, at, by, size, restored? }], oldest first; the
  // last one is what's live. Each version's file is 'ver:<game>:<v>'. A game published before
  // history existed has none: its current file becomes version 1 the first time it's published
  // again (or restored), and until then the list shows it as version 1. (src/server has the same.)
  versionsOf(a) {
    if (a.versions && a.versions.length) return a.versions;
    return [{ v: 1, at: a.updated || a.created || 0, by: a.creator, size: a.size || 0 }];
  }
  // Keep `data` as the game's newest version. `old` is the file it replaces (to make version 1 of
  // a game that has no history yet). Returns the new version's number.
  addVersion(a, data, by, old, restored = 0) {
    if (!a.versions || !a.versions.length) {
      a.versions = [];
      if (old) { this.writeFile('ver:' + a.id + ':1', old); a.versions.push({ v: 1, at: a.updated || a.created || now(), by: a.creator, size: old.length }); }
    }
    const v = (a.versions.length ? a.versions[a.versions.length - 1].v : 0) + 1;
    this.writeFile('ver:' + a.id + ':' + v, data);
    const entry = { v, at: now(), by, size: data.length };
    if (restored) entry.restored = restored;
    a.versions.push(entry);
    let bytes = a.versions.reduce((n, x) => n + (x.size || 0), 0);
    while (a.versions.length > 1 && (a.versions.length > kMaxVersions || bytes > kMaxVersionBytes)) {
      const gone = a.versions.shift();
      bytes -= gone.size || 0;
      this.sql.exec('DELETE FROM files WHERE id = ?', 'ver:' + a.id + ':' + gone.v);
    }
    this.saveAsset(a);
    return v;
  }
  versionsJson(a) {
    const list = this.versionsOf(a), live = list[list.length - 1].v;
    return list.map((x) => {
      const u = this.users.get(x.by);
      return { v: x.v, at: x.at, by: x.by, byName: u ? u.name : (a.builtin ? 'Guts' : '?'), size: x.size, restored: x.restored || 0, live: x.v === live };
    }).reverse();   // newest first
  }

  readFile(id) {
    const parts = [...this.sql.exec('SELECT data FROM files WHERE id = ? ORDER BY part', id)].map((r) => new Uint8Array(r.data));
    if (!parts.length) return null;
    const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
    let at = 0;
    for (const p of parts) { out.set(p, at); at += p.length; }
    return out;
  }

  // --- accounts ---
  isOfficial(u) { return !!this.official && u.id === this.official; }
  isStaff(u) { return this.isOfficial(u) || grantValid(this.official, 'staff', u.id, (u.grants || {}).staff); }
  isVerified(u) { return this.isOfficial(u) || grantValid(this.official, 'verified', u.id, (u.grants || {}).verified); }
  isPartner(u) { return grantValid(this.official, 'partner', u.id, (u.grants || {}).partner); }
  // Boltworks Club tier shown next to their name: 'obc', 'tbc', 'bwc' or '' (the best one they have).
  // A tier is a signed badge the official account gives out, or a membership they pay for (club-pay.js).
  clubOf(u) {
    const g = u.grants || {}, paid = this.paidTierOf(u);
    for (const k of CLUB_TIERS) if ((g[k] && grantValid(this.official, k, u.id, g[k])) || paid === k) return k;
    return '';
  }
  // Why someone can't buy a Boltworks Club item.
  clubItemNote(a) {
    const name = { bwc: 'Boltworks Club', tbc: 'Turbo Boltworks Club', obc: 'Overclocked Boltworks Club' }[a.meta.clubGift] || 'Boltworks Club';
    return 'This is a Boltworks Club item: members of ' + name + (a.meta.clubGift === 'obc' ? '' : ' or higher') + ' get it for free. Join on the Bolts page!';
  }
  claimOfficial(u) {
    if (!this.isOfficial(u) || u.userId === 1) return;
    u.userId = 1; u.username = kStaffName;
    this.takenNames.add(lower(kStaffName));
    this.saveUser(u);
  }
  user(id) {
    let u = this.users.get(id);
    if (u) return u;
    u = { id, name: 'Player', created: now(), lastSeen: 0, ledger: [], grants: {}, owned: [], uploadDay: '', uploadsToday: 0,
      playDay: '', playEarned: 0, lastPlay: 0, banned: false, friends: [], friendIn: [], friendOut: [], following: [], followers: [],
      username: '', userId: 0, pwSalt: '', pwHash: '', keyBlob: '', chats: [], partyInvites: [], learnProgress: { completed: [], current: '', step: 0, practice: false, updatedAt: 0 } };
    this.users.set(id, u);
    this.claimOfficial(u);
    this.saveUser(u);
    return u;
  }
  findUser(id) { return this.users.get(lower(id || '')) || null; }
  findUsername(name) {
    const want = lower(name);
    for (const u of this.users.values()) if (u.userId > 0 && lower(u.username) === want) return u;
    return null;
  }
  // The Guts account (#1) follows every signed-up player. (ServerAccounts.cpp gutsFollows)
  gutsFollows(u) {
    const g = this.findUserId(1);
    if (!g || u.userId <= 1 || g.id === u.id) return;
    const following = g.following || (g.following = []), followers = u.followers || (u.followers = []);
    if (following.includes(u.id) && followers.includes(g.id)) return;
    if (!following.includes(u.id)) following.push(u.id);
    if (!followers.includes(g.id)) followers.push(g.id);
    this.saveUser(g, u);
  }
  findUserId(n) { if (n <= 0) return null; for (const u of this.users.values()) if (u.userId === n) return u; return null; }
  // An account key, or "@name" / a name as shown in games (the in-game player list).
  // The user number (5 or "#5") is the main way to name someone; long account keys,
  // "@username" and names work too. (ServerAccounts.cpp findPerson)
  findPerson(s) {
    if (typeof s === 'number') return this.findUserId(Math.trunc(s));
    s = String(s || '').trim();
    if (/^#?[0-9]{1,11}$/.test(s)) return this.findUserId(Number(s.replace('#', '')));
    const u = this.findUser(s) || this.findUsername(s.replace(/^@/, ''));
    if (u) return u;
    const want = lower(s);
    for (const v of this.users.values()) if (v.userId > 0 && lower(v.name) === want) return v;
    return null;
  }
  balance(u) { return u.ledger.reduce((s, e) => s + e[0], 0); }
  hasRef(u, ref) { return u.ledger.some((e) => e[3] === ref); }
  add(u, amount, reason, ref) {
    u.ledger.push([amount, reason, now(), ref]);
    if (u.ledger.length > 2000) {
      const cut = u.ledger.length - 1500;
      const old = u.ledger.slice(0, cut).reduce((s, e) => s + e[0], 0);
      u.ledger = [[old, 'Earlier history', 0, 'carry'], ...u.ledger.slice(cut)];
    }
    this.saveUser(u);
  }
  isOnline(u) { return now() - u.lastSeen <= kOnlineFor || !!this.sessionOf(u.id); }
  // Privacy, like Roblox's: who sees you online / what you're playing, and who can
  // join you there: 'everyone', 'friends' or 'nobody'. (Server.cpp has the same rules.)
  privacyOf(u) {
    const p = u.privacy || {};
    return { status: PRIVACY.includes(p.status) ? p.status : 'everyone', join: PRIVACY.includes(p.join) ? p.join : 'everyone',
      messages: PRIVACY.includes(p.messages) ? p.messages : 'everyone',
      inventory: PRIVACY.includes(p.inventory) ? p.inventory : 'everyone',   // who sees your inventory
      // Can search engines (Google, Bing...) show your profile? Off until you turn it on (worker/seo.js).
      search: p.search === 'everyone' ? 'everyone' : 'nobody' };
  }
  // Can `viewer` see what `u` owns? (Staff always can, to sort out trades and scams.)
  seesInventory(viewer, u) {
    return (!!viewer && this.isStaff(viewer)) || (this.allows(this.privacyOf(u).inventory, viewer, u) && !this.blocks(viewer, u));
  }
  // Someone's inventory: the catalog items and Library things they own (or made), newest first,
  // with the numbers of the Limited copies they hold. Private things only show to whoever can see them.
  inventoryOf(u, cat = 'all', viewer = null) {
    const items = [];
    for (const id of [...(u.owned || [])].reverse()) {
      const a = this.assets.get(id);
      if (!a || !inInventory(a.kind) || !inventoryCat(cat, a)) continue;
      if (!isCatalogItem(a.kind) && !(viewer ? this.canPlay(a, viewer) : !a.review && (!a.access || a.access === 'public'))) continue;
      const serials = a.limited ? (a.copies || []).filter((c) => c.owner === u.id).map((c) => c.serial).sort((x, y) => x - y) : [];
      items.push(Object.assign(this.publicAsset(a), { serials }));
    }
    return items;
  }
  allows(setting, viewer, u) {
    if (viewer && viewer.id === u.id) return true;
    if (setting === 'everyone') return true;
    return setting === 'friends' && !!viewer && u.friends.includes(viewer.id);
  }
  // Has either of them blocked the other? (Then they can't message, friend, follow, trade or join each other.)
  // The staff action log. action: ban, unban, warn, bolts, badge, unbadge, review, report, delete, comment, item
  // (a staff gift box or item.give), appeal (a ban appeal answered), account (a system event: an account was deleted; by is "system").
  // about: who it was done to (an account id), so the log can link to them.
  staffDid(me, action, text, about = '') {
    this.staffLog.push({ at: now(), by: me.id, action, text, about });
    this.dirty.staffLog = true;
  }
  // --- Promo codes ---
  promoJson(p, t = now()) {
    const status = p.stopped ? 'stopped' : t < p.start ? 'waiting' : p.end && t >= p.end ? 'ended' : 'live';
    const item = p.rewardType === 'item' ? this.assets.get(p.itemId) : null;
    return { code: p.code, rewardType: p.rewardType || 'bolts', itemId: p.itemId || '', itemName: item?.name || '',
      bolts: p.bolts || 0, start: p.start, end: p.end, made: p.made, uses: p.uses, status };
  }
  redeemPromo(me, typed) {
    const code = typed.toUpperCase();
    const p = this.promos.find((x) => x.code === code);
    const t = now();
    if (!PROMO_NAME.test(code) || !p || p.stopped) return fail('That code doesn\'t exist. Check the spelling and try again.');
    if (t < p.start) return fail('That code doesn\'t work yet. Try again later!');
    if (p.end && t >= p.end) return fail('That code has run out.');
    me.promos = me.promos || [];
    if (me.promos.includes(code)) return fail('You already used that code.');
    let item = null;
    if (p.rewardType === 'item') {
      item = this.assets.get(p.itemId);
      if (!item || !item.promoOnly) return fail('This promo item is no longer available.');
      if (me.owned.includes(item.id)) return fail('You already own this item.');
    }
    me.promos.push(code);
    p.uses = (p.uses || 0) + 1;
    this.dirty.promos = true;
    if (item) {
      me.owned.push(item.id);
      this.saveUser(me);
      return okay({ me: this.meJson(me), got: 0, code, rewardType: 'item', itemId: item.id, itemName: item.name });
    }
    this.add(me, p.bolts, 'Promo code ' + code, 'promo:' + code);
    return okay({ me: this.meJson(me), got: p.bolts, code, rewardType: 'bolts' });
  }
  // admin.promos: the list (newest first). admin.promoMake {code, rewardType, bolts|itemId, start, end}. admin.promoStop {code}.
  promoAdmin(name, me, args) {
    const t = now();
    const list = () => okay({ promos: this.promos.slice().reverse().map((p) => this.promoJson(p, t)) });
    if (name === 'admin.promos') return list();
    const code = str(args, 'code').replace(/\s/g, '').toUpperCase();
    if (name === 'admin.promoStop') {
      const p = this.promos.find((x) => x.code === code);
      if (!p) return fail('That code doesn\'t exist.');
      p.stopped = t;
      this.dirty.promos = true;
      this.staffDid(me, 'bolts', 'Stopped the promo code ' + code);
      return list();
    }
    if (!PROMO_NAME.test(code)) return fail('Codes are 3-30 letters and numbers (no spaces or symbols).');
    if (code.startsWith('BOLTS')) return fail('Codes can\'t start with BOLTS (those are the one-person codes).');
    if (this.promos.some((x) => x.code === code)) return fail('There\'s already a code called ' + code + '. Pick another name.');
    const start = Math.max(0, Math.floor(num(args, 'start'))) || t;
    const end = Math.max(0, Math.floor(num(args, 'end')));
    if (end && end <= start) return fail('The end has to be after the start.');
    if (end && end <= t) return fail('That end time has already gone by.');
    const rewardType = str(args, 'rewardType') === 'item' ? 'item' : 'bolts';
    let bolts = 0, itemId = '';
    if (rewardType === 'item') {
      itemId = str(args, 'itemId').trim().replace(/^gb:/, '');
      const item = this.assets.get(itemId);
      if (!item || !isCatalogItem(item.kind)) return fail('Enter the ID of an existing catalog item.');
      if (item.limited) return fail('Limited items cannot be promo-code rewards.');
      if (item.meta && item.meta.award === 'email') return fail('Email-award items cannot be promo-code rewards.');
      item.promoOnly = true;
      item.exclusive = true;
      this.saveAsset(item);
    } else {
      bolts = num(args, 'bolts');
      if (!Number.isInteger(bolts) || bolts < 1 || bolts > kPromoMaxBolts) return fail('Pick an amount between 1 and 1,000,000 Bolts.');
    }
    if (this.promos.length >= kMaxPromos) this.promos.splice(0, 1);
    this.promos.push({ code, rewardType, bolts, ...(itemId ? { itemId } : {}), start, end, made: t, by: me.id, uses: 0 });
    this.dirty.promos = true;
    const rewardText = rewardType === 'item' ? 'item ' + itemId : bolts + ' Bolts';
    this.staffDid(me, 'bolts', 'Made the promo code ' + code + ' (' + rewardText + (end ? ', ends ' + new Date(end * 1000).toISOString().slice(0, 16).replace('T', ' ') + ' UTC' : '') + ')');
    return list();
  }
  // --- The public roadmap and ideas (roadmap.js has the rules) ---
  roadmapView(me) {
    const nameOf = (id) => { const u = this.users.get(id); return u ? { id: u.id, userId: u.userId, name: u.name } : null; };
    return this.roadmap.view(me.userId !== 0 ? me.id : '', nameOf);
  }
  learnOp(name, me, args) {
    if (me.userId <= 0) return fail('Sign in to sync Studio Learn progress.');
    const lessonIds = new Set(["first-build","make-it-move","tiny-obby","first-script","light-up-scene","publish-first-game","meet-explorer","properties-panel","copy-group-organize","color-materials","shape-world","spawn-into-action","collision-course","connect-parts","sound-check","first-gui","make-things-happen","remember-values","find-fix-bugs","build-test-improve"]);
    const saved = me.learnProgress && typeof me.learnProgress === 'object'
      ? me.learnProgress : (me.learnProgress = { completed: [], current: '' });
    if (name === 'learn.progress.get') {
      const completed = Array.isArray(saved.completed) ? [...new Set(saved.completed.filter((x) => typeof x === 'string' && lessonIds.has(x)))] : [];
      const current = typeof saved.current === 'string' && lessonIds.has(saved.current) ? saved.current : '';
      const step = Number.isInteger(saved.step) && saved.step >= 0 && saved.step <= 2 ? saved.step : 0;
      const practice = saved.practice === true;
      const updatedAt = Number.isInteger(saved.updatedAt) && saved.updatedAt >= 0 ? saved.updatedAt : 0;
      return okay({ progress: { completed, current, step, practice, updatedAt } });
    }
    if (name !== 'learn.progress.save') return fail('Unknown request: ' + name);
    if (!Array.isArray(args.completed) || args.completed.length > 20 ||
        args.completed.some((x) => typeof x !== 'string' || !lessonIds.has(x)))
      return fail('Studio Learn progress must contain up to 20 known completed lessons.');
    const previous = Array.isArray(saved.completed) ? saved.completed.filter((x) => typeof x === 'string' && lessonIds.has(x)) : [];
    const completed = [...new Set([...previous, ...args.completed])];
    if (args.current !== undefined && typeof args.current !== 'string') return fail('Studio Learn current lesson must be a lesson ID.');
    const current = args.current || '';
    if (current && !lessonIds.has(current)) return fail('Studio Learn progress contains an unknown current lesson.');
    if (args.step !== undefined && (!Number.isInteger(args.step) || args.step < 0 || args.step > 2))
      return fail('Studio Learn step must be between 0 and 2.');
    if (args.practice !== undefined && typeof args.practice !== 'boolean')
      return fail('Studio Learn practice phase must be a boolean.');
    if (args.updatedAt !== undefined && (!Number.isInteger(args.updatedAt) || args.updatedAt < 0))
      return fail('Studio Learn update timestamp must be a non-negative integer.');
    const previousUpdatedAt = Number.isInteger(saved.updatedAt) && saved.updatedAt >= 0 ? saved.updatedAt : 0;
    const serverNow = now();
    const incomingUpdatedAt = args.updatedAt === undefined ? previousUpdatedAt : Math.min(args.updatedAt, serverNow + 300);
    const acceptResume = args.updatedAt === undefined || incomingUpdatedAt >= previousUpdatedAt;
    const storedCurrent = typeof saved.current === 'string' && lessonIds.has(saved.current) ? saved.current : '';
    const storedStep = Number.isInteger(saved.step) && saved.step >= 0 && saved.step <= 2 ? saved.step : 0;
    const requestedStep = args.step === undefined ? 0 : args.step;
    const storedPractice = saved.practice === true;
    // (no practice given: keep it only for the same lesson; a new lesson starts at its demonstration)
    const requestedPractice = args.practice === undefined ? storedPractice && current === storedCurrent : args.practice;
    const nextCurrent = acceptResume ? current : storedCurrent;
    const nextStep = acceptResume ? requestedStep : storedStep;
    const nextPractice = acceptResume ? requestedPractice : storedPractice;
    const updatedAt = Math.max(serverNow, previousUpdatedAt, incomingUpdatedAt);
    me.learnProgress = { completed, current: nextCurrent, step: nextStep, practice: nextPractice, updatedAt };
    this.saveUser(me);
    return okay({ progress: me.learnProgress });
  }
  // --- Game update logs: a game's creator posts what's new (extras.js has the rules) ---
  gameLogOp(name, me, args) {
    const a = this.assets.get(str(args, 'id'));
    if (!a || a.kind !== 'game' || !this.canPlay(a, me)) return fail('That game doesn\'t exist (any more).');
    if (name === 'gamelog.list') return okay({ entries: gameLogView(a) });
    if (a.creator !== me.id && !this.isStaff(me)) return fail('Only the game\'s creator can post its updates.');
    let r;
    if (name === 'gamelog.post')
      r = gameLogPost(a, say(str(args, 'title'), kLogTitle), say(str(args, 'text'), kLogText, true), randomHex(6), now(), utcDay(now()));
    else if (name === 'gamelog.delete') r = gameLogDelete(a, str(args, 'entry'));
    else return fail('Unknown request: ' + name);
    if (r) return r;
    this.saveAsset(a);
    if (name === 'gamelog.post') this.gameUpdateAlert(a, a.updateLog[0].title, me);
    return okay({ entries: gameLogView(a) });
  }
  // --- Events: timed, with a free item for playing (extras.js has the rules) ---
  eventItem(id) {
    const a = id ? this.assets.get(id) : null;
    return a && isCatalogItem(a.kind) ? { id: a.id, name: a.name, kind: a.kind } : null;
  }
  eventsView(me) { return this.events.view(now(), me.userId > 0 ? me : null, (id) => this.eventItem(id)); }
  eventsOp(name, me, args) {
    if (name === 'events.list') return this.eventsView(me);
    if (name !== 'events.claim') return fail('Unknown request: ' + name);
    if (me.userId === 0) return fail('Sign up to get event items.');
    const e = this.events.claimable(me, str(args, 'id'), now());
    if (e.ok === false) return e;
    const a = e.item ? this.assets.get(e.item) : null;
    me.eventClaims = [...(me.eventClaims || []), e.id].slice(-200);
    let got = null;
    if (a && isCatalogItem(a.kind) && !a.limited && !me.owned.includes(a.id)) {
      me.owned.push(a.id);
      this.giveBundle(me, a);
      a.sales++;
      this.saveAsset(a);
      got = { id: a.id, name: a.name };
      this.notify(me, 'gift', 'You got ' + a.name + ' from the event "' + e.name + '"!', a.id);
    }
    this.saveUser(me);
    return Object.assign(this.eventsView(me), { got });
  }
  eventsAdmin(name, me, args) {
    let r;
    if (name === 'admin.eventSave') {
      const item = str(args, 'item');
      if (item && !this.eventItem(item)) return fail('The event\'s item must be a catalog item (or nothing).');
      const fields = { id: str(args, 'id'), name: cleanText(str(args, 'name'), kEventName), text: cleanText(str(args, 'text'), kEventText, true),
        start: num(args, 'start'), end: num(args, 'end'), item, minutes: num(args, 'minutes') };
      r = this.events.save(fields, 'e' + randomHex(6), now());
      if (r.ok !== false) this.staffDid(me, 'event', (fields.id ? 'Changed' : 'Added') + ' the event "' + r.name + '"');
    } else {
      const x = this.events.list.find((e) => e.id === str(args, 'id'));
      r = this.events.remove(str(args, 'id'));
      if (!r && x) this.staffDid(me, 'event', 'Removed the event "' + x.name + '"');
    }
    if (r && r.ok === false) return r;
    this.dirty.events = true;
    return this.eventsView(me);
  }
  roadmapOp(name, me, args) {
    if (name === 'roadmap.get') return this.roadmapView(me);
    if (me.userId === 0) return fail('Sign up to suggest ideas and vote.');
    let r = null;
    if (name === 'roadmap.suggest')
      r = this.roadmap.suggest(me.id, say(str(args, 'title'), kRoadTitle), say(str(args, 'text'), kRoadText, true), 'i' + randomHex(6), now());
    else if (name === 'roadmap.vote') r = this.roadmap.vote(me.id, str(args, 'id'), args.on !== false);
    else return fail('Unknown request: ' + name);
    if (r) return r;
    this.dirty.roadmap = true;
    return this.roadmapView(me);
  }
  roadmapAdmin(name, me, args) {
    const t = now();
    let r;
    if (name === 'admin.roadmapSave') {
      const fields = { id: str(args, 'id'), title: cleanText(str(args, 'title'), kRoadTitle), text: cleanText(str(args, 'text'), kRoadText, true),
        status: str(args, 'status'), version: cleanText(str(args, 'version'), kRoadVersion) };
      r = this.roadmap.save(fields, 'r' + randomHex(6), t);
      if (r.ok !== false) this.staffDid(me, 'roadmap', (fields.id ? 'Changed' : 'Added') + ' the roadmap item "' + r.title + '"');
    } else if (name === 'admin.roadmapRemove') {
      const x = this.roadmap.items.find((i) => i.id === str(args, 'id'));
      r = this.roadmap.remove(str(args, 'id'));
      if (!r && x) this.staffDid(me, 'roadmap', 'Removed the roadmap item "' + x.title + '"');
    } else if (name === 'admin.ideaAnswer') {
      const answer = str(args, 'answer');
      r = this.roadmap.answer(str(args, 'id'), answer, cleanText(str(args, 'note'), kRoadNote, true), 'r' + randomHex(6), t);
      if (r.ok !== false) {
        const words = { planned: 'Put the idea "' + r.title + '" on the roadmap', declined: 'Said no to the idea "' + r.title + '"', open: 'Reopened the idea "' + r.title + '"' };
        this.staffDid(me, 'roadmap', words[answer], r.by);
        if (answer !== 'open')
          this.notify(this.users.get(r.by), 'roadmap', answer === 'planned' ? 'Staff put your idea "' + r.title + '" on the roadmap!'
            : 'Staff answered your idea "' + r.title + '"' + (r.note ? ': ' + r.note : '.'), r.id);
      }
    } else {
      r = this.roadmap.removeIdea(str(args, 'id'));
      if (r.ok !== false) this.staffDid(me, 'roadmap', 'Deleted the idea "' + r.title + '"', r.by);
    }
    if (r && r.ok === false) return r;
    this.dirty.roadmap = true;
    return this.roadmapView(me);
  }
  // Ban (on) or unban someone, and write it in the staff log ('' = done, else why not).
  // admin.ban and accepting a ban appeal both come here.
  setBan(me, to, on, args) {
    if (this.isOfficial(to)) return 'You can\'t ban yourself.';
    if (on) {
      const reason = str(args, 'reason');
      if (!BAN_REASONS[reason]) return 'Pick a reason for the ban.';
      to.banReason = reason;
      to.banNote = cleanText(str(args, 'note'), 200);
      to.bannedAt = now();
      const days = clamp(num(args, 'days'), 0, 3650);   // 0 = for good
      if (days > 0) to.bannedUntil = to.bannedAt + days * 86400; else delete to.bannedUntil;
    } else {
      delete to.banReason; delete to.banNote; delete to.bannedAt; delete to.bannedUntil;
    }
    to.banned = on;
    // Banned for good: their paid Boltworks Club membership stops too, so they aren't charged again
    // (Terms section 4). A ban for some days leaves it alone.
    if (on && !to.bannedUntil) this.cancelStripeSubs(to, 'banned');
    this.staffDid(me, on ? 'ban' : 'unban', on ? 'Banned ' + to.name + ' (' + (BAN_REASONS[to.banReason] || to.banReason) + ', '
      + (to.bannedUntil ? clamp(num(args, 'days'), 0, 3650) + ' days' : 'for good') + ')' + (to.banNote ? ': "' + to.banNote + '"' : '') : 'Unbanned ' + to.name, to.id);
    this.saveUser(to);
    return '';
  }
  staffLogJson(who) {
    const name = (id) => { const u = this.users.get(id); return u ? { id: u.id, userId: u.userId, name: u.name } : { id, userId: 0, name: id === 'system' ? 'System' : '?' }; };
    const list = who ? this.staffLog.filter((x) => x.by === who || x.about === who) : this.staffLog;
    return list.slice(-200).reverse().map((x) => ({ at: x.at, by: name(x.by), action: x.action, text: x.text, about: x.about ? name(x.about) : null }));
  }
  blocks(a, b) {
    return !!a && !!b && a.id !== b.id && ((a.blocked || []).includes(b.id) || (b.blocked || []).includes(a.id));
  }
  // What `viewer` may know about where `u` is: { online, playing: {game, title, session (null = can't join)} }.
  presence(viewer, u) {
    const pv = this.privacyOf(u);
    if (!this.allows(pv.status, viewer, u) || this.blocks(viewer, u)) return { online: false, playing: null };
    const s = this.sessionOf(u.id);
    const g = s && this.assets.get(s.game);
    const playing = s ? { game: s.game, title: s.title || (g ? g.name : 'a game'), private: s.priv,
      full: this.headcount(s) >= s.max, session: this.allows(pv.join, viewer, u) ? s.id : null } : null;
    const online = this.isOnline(u);
    return { online, playing, dnd: online && !!u.dnd };   // dnd: Do Not Disturb (chats.js)
  }
  // The player badges `u` has earned (PLAYER_BADGES), each { key, name, need }.
  playerBadgesOf(u) {
    const games = [...this.assets.values()].filter((a) => a.kind === 'game' && a.creator === u.id);
    const visits = games.reduce((n, a) => n + (a.plays || 0), 0);
    const items = (u.owned || []).filter((id) => { const a = this.assets.get(id); return a && isCatalogItem(a.kind); }).length;
    const has = { creator: games.length > 0, builder: visits >= 100, architect: visits >= 1000, friendly: u.friends.length >= 20,
      collector: items >= 10, oldtimer: now() - (u.created || now()) >= 365 * 86400 };
    return PLAYER_BADGES.filter((b) => has[b.key]);
  }
  badgesOf(u) {
    const b = [];
    if (this.isOfficial(u)) b.push('admin');
    for (const [key, sig] of Object.entries(u.grants || {})) if (grantValid(this.official, key, u.id, sig)) b.push(key);
    return b;
  }

  publicUser(u) {
    return { id: u.id, name: u.name, username: u.username, userId: u.userId, verified: this.isVerified(u),
      staff: this.isStaff(u), partner: this.isPartner(u), club: this.clubOf(u), official: this.isOfficial(u), created: u.created, banned: u.banned,
      pastNames: u.pastNames || [],
      banReason: u.banned ? (u.banReason || '') : undefined };
  }
  meJson(u) {
    const today = utcDay(now());
    return Object.assign(this.publicUser(u), {
      bolts: this.balance(u), hasPassword: !!u.keyBlob, grants: Object.entries(u.grants || {}),
      canDaily: !this.hasRef(u, 'daily:' + today),
      playEarnedToday: u.playDay === today ? u.playEarned : 0,
      uploadsLeft: this.isVerified(u) ? -1 : kDailyUploadsUnverified - (u.uploadDay === today ? u.uploadsToday : 0),
      publicModelsLeft: this.publicModelsLeft(u),
      owned: [...u.owned].sort(),
      avatar: u.avatar || null,
      email: maskEmail(u.emailVerified ? u.email : ''), emailPending: maskEmail(u.pendingEmail || ''),
      twoStep: !!(u.twoStep && u.emailVerified), canMail: this.canMail, authApp: !!u.totpSecret, recoveryKey: !!u.recoveryPublicKey, recoveryKeyAt: u.recoveryKeyAt || 0, privacy: this.privacyOf(u),
      live: u.userId > 0 && this.liveOn() ? this.liveTopic(u) : '',   // the website listens here for news about you
      dnd: !!u.dnd,   // Do Not Disturb (chats.js)
      gear: (u.gear || []).filter((g) => u.owned.includes(g)),
      // Emotes in the emote menu's slots ('' = empty) and the animation pack, all things they own.
      emotes: this.emoteSlots(u),
      animPack: u.animPack && u.owned.includes(u.animPack) ? u.animPack : '',
      // Banned: what for and until when (the app and the site show a ban screen).
      ban: u.banned ? { reason: u.banReason || '', title: BAN_REASONS[u.banReason] || 'Breaking the rules',
        note: u.banNote || '', at: u.bannedAt || 0, until: u.bannedUntil || 0,
        appeal: this.myAppeal(u), canAppeal: this.canAppeal(u) } : null,
      // Staff warnings not seen yet (shown once, until "I understand").
      warnings: (u.warnings || []).filter((w) => !w.seen)
        .map((w) => ({ id: w.id, reason: w.reason, title: BAN_REASONS[w.reason] || 'Breaking the rules', note: w.note, at: w.at })),
      warningCount: (u.warnings || []).length,
      unreadMessages: (u.inbox || []).filter((m) => !m.read).length,
      unreadNotes: (u.notes || []).filter((n) => !n.read).length,
    });
  }

  // --- email codes ---
  // Make a code for `purpose` and put an email with it in the outbox. Returns an error text, or ''.
  mailCode(u, purpose, to, subject, what) {
    if (!this.canMail) return 'Email isn\'t set up on this server yet, so it can\'t send codes.';
    const t = now();
    u.mailTimes = (u.mailTimes || []).filter((x) => t - x < 86400);
    const last = u.codes && u.codes[purpose];   // one of each kind of email a minute
    if (last && last.sent && t - last.sent < kMailGap) return 'We just sent a code. Wait a minute and try again.';
    if (u.mailTimes.length >= kMailsPerDay) return 'That\'s enough emails for today. Try again tomorrow.';
    const code = sixDigits();
    u.codes = u.codes || {};
    u.codes[purpose] = { hash: hashHex(code + ':' + u.id + ':' + purpose), exp: t + kCodeMinutes * 60, tries: 0, sent: t };
    u.mailTimes.push(t);
    this.saveUser(u);
    this.outbox.push({ to, subject, text: 'Hi ' + (u.username || u.name) + ',\n\n' + what + '\n\n    ' + code + '\n\n'
      + 'The code works for ' + kCodeMinutes + ' minutes. If you didn\'t ask for this, you can ignore this email.\n\n- Guts&Bolts',
      code });
    return '';
  }
  // Check a code: '' if right (and it's used up), else what went wrong.
  checkCode(u, purpose, code) {
    const c = u.codes && u.codes[purpose];
    if (!c || now() > c.exp) return 'That code has expired. Ask for a new one.';
    if (c.tries >= kCodeTries) return 'Too many wrong codes. Ask for a new one.';
    if (hashHex(String(code || '').trim() + ':' + u.id + ':' + purpose) !== c.hash) {
      c.tries++;
      this.saveUser(u);
      return 'That code isn\'t right.';
    }
    delete u.codes[purpose];
    this.saveUser(u);
    return '';
  }
  // Which email service is set up, and what's missing (for the Staff page).
  mailStatus() {
    const env = this.env;
    const service = env.BREVO_API_KEY ? 'Brevo' : env.RESEND_API_KEY ? 'Resend' : env.MAIL_DEBUG ? 'test mode (codes go in the log)' : '';
    let problem = '';
    if (!service) problem = 'Email isn\'t set up yet: add a BREVO_API_KEY secret and a MAIL_FROM variable in Cloudflare (see the README).';
    else if (!env.MAIL_DEBUG && !env.MAIL_FROM) problem = 'There\'s an API key, but no MAIL_FROM variable (the address emails come from). Add it in Cloudflare.';
    return { service, from: env.MAIL_FROM || '', on: this.canMail, problem, last: this.mailLast };
  }
  // Fetch the preview cards for Lyreto links that were just set (after the request, like emails).
  async fetchLyretoCards() {
    for (const [kind, id] of this.lyretoQueue.splice(0)) {
      const o = kind === 'group' ? this.groups.get(id) : this.assets.get(id);
      if (!o || !o.lyreto) continue;
      const link = o.lyreto;
      let card = null;
      try {
        const res = await fetch(link, { headers: { accept: 'text/html' }, signal: AbortSignal.timeout(5000) });
        if (res.ok && lyretoLink(res.url) !== null) card = lyretoCardFrom((await res.text()).slice(0, 300000));
      } catch { /* Lyreto didn't answer: the page shows the plain link */ }
      if (o.lyreto !== link) continue;   // it was changed while we waited
      if (card) o.lyretoCard = card; else delete o.lyretoCard;
      if (kind === 'group') this.saveGroup(o); else this.saveAsset(o);
    }
    this.flush();
  }
  // Set a game's or group's Lyreto link (false when it isn't one).
  setLyreto(kind, o, raw) {
    const link = lyretoLink(raw);
    if (link === null) return false;
    if (link !== (o.lyreto || '')) {
      delete o.lyretoCard;
      if (link) { o.lyreto = link; this.lyretoQueue.push([kind, o.id]); } else delete o.lyreto;
    }
    return true;
  }
  lyretoJson(o) { return o.lyreto ? Object.assign({ link: o.lyreto }, o.lyretoCard || {}) : undefined; }
  // The second half of chat.translate: ask the translator, then filter and remember what it said.
  async translate(answer) {
    const { text, from, to } = answer.translate;
    let said = '';
    try {
      const r = await this.env.AI.run(kTranslateModel, { text, source_lang: from, target_lang: to });
      said = cleanText(r && typeof r.translated_text === 'string' ? r.translated_text : '', 400);
    } catch { /* the translator is busy or out of today's free use */ }
    if (!said) return fail('Couldn\'t translate that right now.');
    said = filterText(said);
    if (!this.translations) this.translations = new Map();
    this.translations.set(from + '|' + to + '|' + text, said);
    if (this.translations.size > kTranslateCache) this.translations.delete(this.translations.keys().next().value);
    return okay({ text: said, from, to });
  }
  // Send what's in the outbox (after the request, so the answer isn't held up by much).
  async sendMail() {
    const mails = this.outbox.splice(0);
    for (const m of mails) {
      const from = this.env.MAIL_FROM || '', fromName = this.env.MAIL_NAME || 'Guts&Bolts';
      let error = '';
      try {
        let res = null;
        if (this.env.BREVO_API_KEY) {
          res = await fetch('https://api.brevo.com/v3/smtp/email', { method: 'POST',
            headers: { 'api-key': this.env.BREVO_API_KEY, 'content-type': 'application/json', accept: 'application/json' },
            body: JSON.stringify({ sender: { name: fromName, email: from }, to: [{ email: m.to }], subject: m.subject, textContent: m.text }) });
        } else if (this.env.RESEND_API_KEY) {
          res = await fetch('https://api.resend.com/emails', { method: 'POST',
            headers: { authorization: 'Bearer ' + this.env.RESEND_API_KEY, 'content-type': 'application/json' },
            body: JSON.stringify({ from: fromName + ' <' + from + '>', to: [m.to], subject: m.subject, text: m.text }) });
        } else {
          console.log('MAIL (MAIL_DEBUG) to ' + m.to + ': ' + m.subject + (m.code ? ' code ' + m.code : '') + '\n' + m.text);
        }
        // The email service says what went wrong (a bad key, a sender it doesn't know...) in its answer.
        if (res && !res.ok) error = (this.env.BREVO_API_KEY ? 'Brevo' : 'Resend') + ' said ' + res.status + ': ' + (await res.text()).slice(0, 300);
      } catch (e) {
        error = 'Couldn\'t reach the email service: ' + (e && e.message || e);
      }
      if (error) console.log('Couldn\'t send an email: ' + error);
      this.mailLast = { at: now(), to: maskEmail(m.to), ok: !error, error };
    }
  }
  // The example games (see EXAMPLE_GAMES): added once, kept up to date with the
  // copies that come with the server, and owned by the staff account (Guts).
  // The Verified Hat (see VERIFIED_HAT): an award, not for sale.
  addVerifiedHat() {
    if (!this.official) return;
    const text = JSON.stringify(VERIFIED_HAT), data = new TextEncoder().encode(text);
    let a = this.assets.get(VERIFIED_HAT_ID);
    if (!a) {
      a = { id: VERIFIED_HAT_ID, kind: 'hat', name: 'Verified Hat', creator: this.official, price: 0, created: now(), sales: 0,
        plays: 0, size: 0, meta: { award: 'email', model: true }, builtin: true, likes: 0, dislikes: 0 };
      this.assets.set(a.id, a);
    }
    a.meta = Object.assign(a.meta || {}, { award: 'email', model: true });   // a 3D hat (older copies lacked "model")
    a.description = 'Given to everyone who confirms their email address. Can\'t be bought: add and confirm an email in Settings to get it.';
    if (a.size !== data.length) { a.size = data.length; a.updated = now(); this.writeFile(a.id, data); }
    this.saveAsset(a);
  }

  // Someone's emote slots: kEmoteSlots item ids ('' = empty), only emotes they still own.
  emoteSlots(u) {
    const out = [];
    for (let i = 0; i < kEmoteSlots; i++) {
      const id = (u.emotes || [])[i] || '';
      const a = id ? this.assets.get(id) : null;
      out.push(a && a.kind === 'emote' && u.owned.includes(id) ? id : '');
    }
    return out;
  }

  // The starter emotes and animation packs (assets/emotes/emotes.gbemotes): added once, kept
  // up to date, owned by the staff account (Guts), each with its picture (a render of the
  // character mid-move, made by Studio: GutsAndBolts --emote-pictures).
  addStarterEmotes() {
    if (!this.official || !emotesText) return;
    let list = [], pictures = {};
    try { list = JSON.parse(emotesText).catalog || []; } catch { list = []; }
    try { pictures = JSON.parse(emotePicturesText || '{}'); } catch { pictures = {}; }
    for (const it of list) {
      if (!it || !it.id || !isEmoteItem(it.kind)) continue;
      const file = it.kind === 'emote' ? { format: 'gbanim', clip: it.clip } : { format: 'gbanimpack', clips: it.clips };
      const data = new TextEncoder().encode(JSON.stringify(file));
      let a = this.assets.get(it.id);
      if (!a) {
        a = { id: it.id, kind: it.kind, name: cleanText(it.name, 50), creator: this.official, price: Math.max(0, it.price | 0),
          created: now(), sales: 0, plays: 0, size: 0, meta: {}, builtin: true, likes: 0, dislikes: 0 };
        this.assets.set(a.id, a);
      }
      a.description = cleanText(it.description || '', 1000, true);
      if (a.size !== data.length) { a.size = data.length; a.updated = now(); this.writeFile(a.id, data); }
      if (pictures[it.id]) {
        const pic = b64ToBytes(pictures[it.id]);
        if (a.thumbSize !== pic.length) { this.writeFile('thumb:' + a.id, pic); a.thumb = now(); a.thumbSize = pic.length; }
      }
      this.saveAsset(a);
    }
  }

  // Event items made in code (a .gbitems file, like assets/christmas/christmas-2026.gbitems or
  // assets/catalog/mesh-catalog.gbitems): their textures as Decals, the accessories and gear
  // (Exclusive ones only from gift boxes) and the gift
  // boxes (on sale until the event day, then they open: see openGiftBoxes). Added once and
  // owned by the staff account (Guts); the model and texture are kept up to date. Price,
  // the off-sale time and Exclusive are only set the first time, so staff can change them
  // on the item's page afterwards. (src/server/Server.cpp addEventItems does the same.)
  addEventItems(text) {
    if (!this.official || !text) return;
    let file = null;
    try { file = JSON.parse(text); } catch { file = null; }
    if (!file || file.format !== 'gbitems') return;
    for (const d of file.decals || []) {
      if (!d || typeof d.id !== 'string' || typeof d.data !== 'string') continue;
      const data = b64ToBytes(d.data);
      let a = this.assets.get(d.id);
      if (!a) {
        a = { id: d.id, kind: 'decal', name: cleanText(d.name || d.id, 50), creator: this.official, price: 0, created: now(),
          sales: 0, plays: 0, size: 0, meta: {}, builtin: true, likes: 0, dislikes: 0, access: 'public' };
        this.assets.set(a.id, a);
      }
      a.meta = Object.assign(a.meta || {}, { ext: data[0] === 0xff ? 'jpg' : 'png' });
      a.description = cleanText(d.description || '', 1000, true);
      if (a.srcHash !== fnv(d.data)) { a.srcHash = fnv(d.data); a.size = data.length; a.updated = now(); this.writeFile(a.id, data); }
      this.saveAsset(a);
    }
    // (Bundles last: what's in them has to be there first.)
    const items = (file.items || []).filter((it) => it && typeof it.id === 'string');
    for (const it of [...items.filter((x) => x.kind !== 'bundle'), ...items.filter((x) => x.kind === 'bundle')]) {
      // What the item's file is, by kind: an accessory (a mesh and its texture), a clothing
      // picture (the shirt and pants templates), or a bundle (its items and a new body).
      let src = null, data = null, meta = null;
      if (isAccessory(it.kind) && it.accessory) {
        src = JSON.stringify(it.accessory);
        data = new TextEncoder().encode(src);
        meta = { model: true };
      } else if (it.kind === 'gear' && it.gear) {
        // Gear: one Tool (a mesh Handle and its script), the same file Studio publishes.
        src = JSON.stringify(it.gear);
        data = new TextEncoder().encode(src);
        if (gearProblem(data)) continue;
        meta = {};
      } else if ((it.kind === 'shirt' || it.kind === 'pants') && typeof it.image === 'string') {
        src = it.image;
        data = b64ToBytes(it.image);
        const size = pngSize(data);
        if (!size || size[0] !== kTemplateW || size[1] !== kTemplateH) continue;
        meta = { image: true, ext: 'png' };
      } else if (it.kind === 'bundle' && it.bundle) {
        const list = this.bundleItems(it.bundle.items);
        const body = it.bundle.body ? bundleBody(it.bundle.body) : null;
        if (typeof list === 'string' || typeof body === 'string') { console.log('Event bundle ' + it.id + ': ' + (typeof list === 'string' ? list : body)); continue; }
        const file = { format: 'gbbundle', items: list, headless: false };
        if (body) file.body = body;
        src = JSON.stringify(file);
        data = new TextEncoder().encode(src);
        meta = body ? { items: list, body: true } : { items: list };
      } else continue;
      let a = this.assets.get(it.id);
      if (!a) {
        a = { id: it.id, kind: it.kind, name: cleanText(it.name, 50), creator: this.official, price: Math.max(0, it.price | 0),
          created: now(), sales: 0, plays: 0, size: 0, meta: {}, builtin: true, likes: 0, dislikes: 0 };
        if (it.exclusive) a.exclusive = true;
        if (it.offsaleAt) a.offsaleAt = Math.max(0, Number(it.offsaleAt) || 0);
        if (typeof it.giftItem === 'string') a.giftItem = it.giftItem;
        this.assets.set(a.id, a);
      }
      a.meta = Object.assign(a.meta || {}, meta);
      a.description = cleanText(it.description || '', 1000, true);
      // (by what's in it, not its size: moving a hat a little doesn't change how long the file is)
      if (a.srcHash !== fnv(src)) { a.srcHash = fnv(src); a.size = data.length; a.updated = now(); this.writeFile(a.id, data); }
      this.saveAsset(a);
    }
  }

  // The Gutstober items (GUTSTOBER_ITEMS, by asset ID) go off sale when it ends.
  // Done once per item (staff can change the date afterwards on the item's page).
  timeGutstoberItems() {
    const t = now();
    for (const a of this.assets.values()) {
      if (GUTSTOBER_ITEMS.has(a.id)) {
        if (!isCatalogItem(a.kind) || a.timedFor || a.exclusive) continue;
        a.timedFor = 'gutstober';
        a.offsaleAt = gutstoberEnd(a.created || t);
        this.saveAsset(a);
      } else if (a.timedFor === 'gutstober' && a.creator !== this.official) {
        // Timed by mistake: this used to go by name, so players' own "Pumpkin" uploads
        // (like item 140) were timed too. Put them back on sale for good.
        delete a.timedFor;
        a.offsaleAt = 0;
        this.saveAsset(a);
      }
    }
  }
  isOffsale(a, t = now()) { return !!(a.meta && a.meta.staffOffsale) || (!!a.offsaleAt && t >= a.offsaleAt); }

  // Gift boxes: a timed item staff point at another item (a.giftItem). Once the box goes
  // off sale, everyone who owns it gets that item (usually an Exclusive one, hidden from the
  // catalog). Checked at most every 30 seconds, so people who get a box later (a trade) get it too.
  // A Limited box gives one per copy (c.gifted), so passing a copy around doesn't hand out more.
  openGiftBoxes(force = false) {
    const t = now();
    if (!force && this.giftsChecked && t - this.giftsChecked < 30) return;
    this.giftsChecked = t;
    for (const box of this.assets.values()) {
      if (!box.giftItem || !this.isOffsale(box, t)) continue;
      const gift = this.assets.get(box.giftItem);
      if (!gift || gift.id === box.id) continue;
      const give = (u) => {
        if (!u || u.owned.includes(gift.id)) return;
        u.owned.push(gift.id);
        this.giveBundle(u, gift);
        gift.sales++;
        this.saveAsset(gift); this.saveUser(u);
        this.notify(u, 'gift', 'Your ' + box.name + ' opened! You got ' + gift.name + '.', gift.id);
      };
      if (box.limited) {
        for (const c of box.copies || []) {
          if (c.gifted) continue;
          give(this.users.get(c.owner));
          c.gifted = true;
          this.saveAsset(box);
        }
      } else {
        for (const u of this.users.values()) if (u.owned.includes(box.id)) give(u);
      }
    }
  }

  // Auctions whose time ran out: every bidder still on the list wins the item. (Checked on
  // every request; it's quick, only items with a running auction are looked at.)
  finishAuctions(t = now()) {
    for (const a of this.assets.values()) {
      const au = a.auction;
      if (!au || au.done || t < au.endsAt) continue;
      au.done = true;
      this.recordAuctionEvent(a, 'auction_completed', 'Guts&Bolts', Math.max(0, ...au.bids.map((bid) => bid.amount)));
      for (const b of au.bids) {
        const u = this.users.get(b.by);
        if (!u) continue;
        if (u.owned.includes(a.id)) {   // (they got it some other way meanwhile: their Bolts back)
          this.add(u, b.amount, 'Auction for ' + a.name + ' (you already had it)', 'auctionback:' + a.id + ':' + randomHex(4));
          continue;
        }
        u.owned.push(a.id);
        this.giveBundle(u, a);
        a.sales++;
        this.saveUser(u);
        this.notify(u, 'auction', 'You won the auction for ' + a.name + ' with a bid of ' + b.amount + ' Bolts! It\'s yours.', a.id);
      }
      this.saveAsset(a);
    }
  }
  // What the item page shows about an auction. need: the least a new bidder has to bid.
  auctionJson(a, me) {
    const au = a.auction;
    if (!au) return undefined;
    const bids = au.bids.map((b) => { const u = this.users.get(b.by); return { id: b.by, name: u ? u.name : '?', userId: u ? u.userId : 0, amount: b.amount, at: b.at }; });
    const mine = me ? au.bids.find((b) => b.by === me.id) : null;
    return { copies: au.copies, minBid: au.minBid, startedAt: au.startedAt, endsAt: au.endsAt, done: !!au.done, cancelled: au.cancelled ? true : undefined,
      bids, need: au.bids.length < au.copies ? au.minBid : au.bids[au.bids.length - 1].amount + 1, myBid: mine ? mine.amount : 0 };
  }
  auctionOpen(a, t = now()) { return !!a.auction && !a.auction.done && !a.auction.cancelled && t < a.auction.endsAt; }

  giveVerifiedHat(u) {
    const a = this.assets.get(VERIFIED_HAT_ID);
    if (!a || !u.emailVerified || u.owned.includes(a.id)) return;
    u.owned.push(a.id);
    a.sales++;
    this.saveAsset(a);
  }

  // A bundle's items (meta.items from an upload): ids of catalog items that exist, no repeats,
  // no bundles inside bundles, nothing Limited (numbered copies can't be handed out). A string
  // says what's wrong.
  bundleItems(list) {
    if (list === undefined) return [];
    if (!Array.isArray(list)) return 'That bundle\'s item list looks wrong.';
    const out = [];
    for (const raw of list) {
      const id = String(raw).trim();
      const it = this.assets.get(id);
      if (!it || !isCatalogItem(it.kind)) return 'There\'s no catalog item with ID ' + id + '.';
      if (it.kind === 'bundle') return 'A bundle can\'t have another bundle in it.';
      if (it.limited) return it.name + ' is Limited, so it can\'t go in a bundle.';
      if (!out.includes(it.id)) out.push(it.id);
    }
    if (out.length > kBundleMost) return 'A bundle can have at most ' + kBundleMost + ' items.';
    return out;
  }
  // Someone just got a bundle: they get everything in it too (things they already have are skipped).
  giveBundle(u, a) {
    if (!a || a.kind !== 'bundle') return;
    for (const id of (a.meta && a.meta.items) || []) {
      const it = this.assets.get(id);
      if (!it || it.limited || u.owned.includes(id)) continue;
      u.owned.push(id);
    }
  }
  // The Headless Head (see HEADLESS_HEAD_ID): a bundle that hides your head and face. Added
  // once, owned by Guts; staff can change its price and words afterwards like any item.
  addHeadlessHead() {
    if (!this.official) return;
    let a = this.assets.get(HEADLESS_HEAD_ID);
    if (a) return;
    const data = new TextEncoder().encode(JSON.stringify({ format: 'gbbundle', items: [], headless: true }));
    a = { id: HEADLESS_HEAD_ID, kind: 'bundle', name: 'Headless Head', creator: this.official, price: 3100, created: now(), sales: 0,
      plays: 0, size: data.length, meta: { items: [], headless: true }, builtin: true, likes: 0, dislikes: 0,
      description: 'Who needs a head anyway? Wear it and your head (and face) disappear, leaving just your hat floating there.' };
    this.writeFile(a.id, data);
    this.assets.set(a.id, a);
    this.saveAsset(a);
  }

  // Guts (the staff account) owns them, so it can open one in Studio and publish its own
  // changes (new sounds, say). Once it has, those are kept: a newer copy that comes with the
  // server no longer replaces them. a.shipped is a fingerprint of the copy the server last put
  // there; the live file matching it means nobody has changed the game since. (src/server too)
  addExampleGames(list = EXAMPLE_GAMES) {
    if (!this.official) return;
    for (const ex of list) {
      let info = {};
      try { info = JSON.parse(ex.text).info || {}; } catch { continue; }
      const data = new TextEncoder().encode(ex.text);
      const shipped = fingerprint(data);
      let a = this.assets.get(ex.id);
      if (!a) {
        a = { id: ex.id, kind: 'game', name: cleanText(info.title || 'Game', 50), creator: this.official, price: 0,
          created: now(), sales: 0, plays: 0, size: 0, meta: {}, access: 'public', genres: ex.genres, maxPlayers: ex.maxPlayers || 12,
          builtin: true, likes: 0, dislikes: 0 };
        if (ex.since) { a.access = 'private'; a.waitsFor = ex.since; }
        this.assets.set(a.id, a);
      }
      // (older servers didn't keep the fingerprint: they always put the newest copy in, so the
      // live one is the server's own and the newest copy goes in as before)
      const live = a.size ? this.readFile(a.id) : null;
      const edited = !!(a.shipped && live && fingerprint(live) !== a.shipped);
      if (edited) continue;   // Guts changed it in Studio: theirs stays, words and all
      a.description = cleanText(info.description || '', 1000, true);
      if (!live || !sameBytes(live, data)) {
        if (a.versions && a.versions.length) this.addVersion(a, data, this.official, null);   // (if it has a history, this is a new version)
        a.size = data.length; a.updated = now(); this.writeFile(a.id, data);
      }
      a.shipped = shipped;
      this.saveAsset(a);
    }
  }

  // Built-in games waiting for an app version (EXAMPLE_GAMES' since): once the newest release
  // (latest.json, written by the release workflow) is that version or newer, they go public.
  // If staff picked who can play one meanwhile, that's kept.
  gamesWaiting() { return [...this.assets.values()].filter((a) => a.builtin && a.waitsFor); }
  async openWaitingGames() {
    this.waitingCheckedAt = now();
    const waiting = this.gamesWaiting();
    if (!waiting.length || !this.env.DOWNLOADS) return;
    let version = '';
    try {
      const file = await this.env.DOWNLOADS.get('latest.json');
      version = String(file ? JSON.parse(await file.text()).version || '' : '');
    } catch { return; }   // the next check will do
    for (const a of waiting) {
      if (!versionAtLeast(version, a.waitsFor)) continue;
      delete a.waitsFor;
      if (a.access === 'private') { a.access = 'public'; a.created = a.updated = now(); }
      this.saveAsset(a);
      this.syncSearch(a);
    }
    this.flush();
  }

  // What someone is wearing (their avatar's items), as the catalog shows them.
  wornItems(u) {
    const ids = u && u.avatar && Array.isArray(u.avatar.wearing) ? u.avatar.wearing : [];
    return this.wearableList(ids);
  }
  wearableList(ids) { return ids.map((id) => this.wearableJson(id)).filter(Boolean); }
  // A bundle piece's id ("137-leftarm"): the body bundle and the part's rig name, or null.
  bundlePiece(id) {
    const s = String(id || ''), cut = s.lastIndexOf('-');
    const part = cut > 0 ? PIECE_PARTS[s.slice(cut + 1)] : null;
    const a = part ? this.assets.get(s.slice(0, cut)) : null;
    return a && a.kind === 'bundle' && a.meta && a.meta.body ? { bundle: a, part } : null;
  }
  // Can `u` wear this? Things they own, and the pieces of body bundles they own.
  canWear(u, id) {
    if (u.owned.includes(id)) return true;
    const p = this.bundlePiece(id);
    return !!p && u.owned.includes(p.bundle.id);
  }
  // Something worn, as the catalog shows it. A bundle piece looks like a single body part
  // (kind 'bodypart') whose body comes from its bundle (meta.bundle), so everything that
  // draws body parts draws it too.
  wearableJson(id) {
    const a = this.assets.get(id);
    if (a) return this.publicAsset(a);
    const p = this.bundlePiece(id);
    if (!p) return null;
    return Object.assign(this.publicAsset(p.bundle), { id: pieceIdOf(p.bundle.id, p.part), kind: 'bodypart', name: p.bundle.name + ': ' + p.part,
      price: 0, sales: 0, limited: undefined, auction: undefined, meta: { bodyPart: p.part, bundle: p.bundle.id } });
  }

  publicAsset(a, me = null) {
    const c = this.users.get(a.creator);
    return { id: a.id, num: a.num || 0, kind: a.kind, name: a.name, description: a.description, creator: a.creator, price: a.price,
      created: a.created, sales: a.sales, plays: a.plays, size: a.size, meta: a.meta || {},
      creatorName: c ? c.name : (a.builtin ? 'Guts' : '?'), creatorVerified: !!c && this.isVerified(c), creatorStaff: !!c && this.isStaff(c), thumb: a.thumb || 0,
      icon: a.icon || 0, access: hasAccess(a.kind) ? (a.access || 'public') : undefined,
      badges: a.kind === 'game' ? (a.badges || []) : undefined,
      genres: a.kind === 'game' ? (a.genres || []) : undefined, allowGear: a.kind === 'game' ? !!a.allowGear : undefined, maxPlayers: a.kind === 'game' ? (a.maxPlayers || kDefaultMax) : undefined,
      likes: hasVotes(a.kind) ? (a.likes || 0) : undefined, dislikes: hasVotes(a.kind) ? (a.dislikes || 0) : undefined,
      updated: a.updated || a.created, playing: a.kind === 'game' ? this.playingIn(a.id) : undefined,
      myVote: me && a.votes ? (a.votes[me.id] || 0) : undefined, limited: this.limitedJson(a),
      favorites: a.kind === 'game' || isCatalogItem(a.kind) || this.auctionOpen(a, now()) ? (a.favorites || 0) : undefined,
      featured: a.kind === 'game' && a.featured > 0 ? true : undefined,
      rating: a.kind === 'game' ? (a.rating || '') : undefined,
      launchpad: a.kind === 'game' && a.launchpad ? a.launchpad.stage : undefined,   // in Launchpad (launchpad.js)   // content level (ratings.js; '' = none yet)
      comments: a.kind === 'game' ? !a.commentsOff : undefined, commentCount: a.kind === 'game' ? (a.comments || []).length : undefined,
      myFavorite: !me ? undefined : a.kind === 'game' ? (me.favorites || []).includes(a.id)
        : (isCatalogItem(a.kind) || this.auctionOpen(a, now())) ? (me.itemFavorites || []).includes(a.id) : undefined,
      offsaleAt: a.offsaleAt || 0, offsale: this.isOffsale(a), staffOffsale: !!(a.meta && a.meta.staffOffsale),
      limitedType: a.limited ? limitedTypeOf(a) : undefined, review: a.review || undefined, reviewNote: a.reviewNote || undefined,
      exclusive: a.exclusive ? true : undefined, gift: a.giftItem ? true : undefined, auction: this.auctionJson(a, me),
      clubGift: a.meta && a.meta.clubGift || undefined,   // a Boltworks Club item: free for this tier and up (club-pay.js)
      giftItem: a.giftItem && me && this.isStaff(me) ? this.giftJson(a) : undefined,   // (staff only: it's a surprise)
      privatePrice: a.kind === 'game' ? (a.privatePrice || 0) : undefined,
      lyreto: a.kind === 'game' ? this.lyretoJson(a) : undefined,
      shots: a.kind === 'game' ? (a.shots || []).map((x) => x.id) : undefined,
      group: a.kind === 'game' ? this.groupJson(a.group) : undefined, ...this.licenseJson(a), ...this.takedownJson(a) };   // (takedown: game-takedown.js)   // (license, howto: licenses.js)
  }
  giftJson(a) { const g = this.assets.get(a.giftItem); return { id: a.giftItem, num: g ? g.num || 0 : 0, name: g ? g.name : '?' }; }
  groupJson(id) { const g = id ? this.groups.get(id) : null; return g ? { id: g.id, name: g.name, color: g.color } : undefined; }
  publicModelsLeft(u) {   // -1 = no limit
    if (this.isVerified(u)) return -1;
    const used = u.publicWeek === weekOf(now()) ? (u.publicThisWeek || 0) : 0;
    return Math.max(0, kPublicModelsPerWeek - used);
  }
  publicModelOk(u) { return this.publicModelsLeft(u) !== 0; }
  publicModelLimitText() {
    return 'You\'ve made ' + kPublicModelsPerWeek + ' models public this week. Publish it as private for now, or get Verified for no limit.';
  }
  countPublicModel(u) {
    if (this.isVerified(u)) return;
    const w = weekOf(now());
    if (u.publicWeek !== w) { u.publicWeek = w; u.publicThisWeek = 0; }
    u.publicThisWeek++;
    this.saveUser(u);
  }
  // When your private server of a game runs out (0 = you don't have one).
  privateUntil(u, gameId) { const t = (u.privateServers || {})[gameId] || 0; return t > now() ? t : 0; }
  // Can `u` start a private server of this game? Free unless its creator set a price.
  privateBlocked(u, gameId) {
    const a = this.assets.get(gameId);
    if (!a || a.kind !== 'game' || !(a.privatePrice > 0) || a.creator === u.id || this.isStaff(u) || this.privateUntil(u, gameId)) return '';
    return 'Private servers of ' + a.name + ' cost ' + a.privatePrice + ' Bolts for ' + kPrivateDays + ' days. Buy one on the game\'s page first.';
  }
  playingIn(gameId) {   // people in the game's servers right now
    let n = 0;
    for (const s of this.sessions.values()) if (s.game === gameId) n += this.headcount(s);
    return n;
  }
  // New decals, sounds and T-shirts waiting for a staff check (oldest first).
  uploadsToReview() {
    return [...this.assets.values()].filter((a) => a.review === 'pending').sort((x, y) => (x.updated || x.created) - (y.updated || y.created))
      .slice(0, 50).map((a) => this.publicAsset(a));
  }
  // Can `me` see and play this game? (Other kinds of things are always visible, unless they're
  // waiting for a staff check.)
  canPlay(a, me) {
    if (a.review === 'removed' && !this.isStaff(me)) return false;   // a game staff took down: only staff (game-takedown.js)
    if (a.review && a.creator !== me.id && !this.isStaff(me)) return false;   // waiting for (or failed) a staff check
    if (!hasAccess(a.kind) || !a.access || a.access === 'public') return true;
    if (a.creator === me.id || this.isStaff(me)) return true;
    if (a.access === 'friends') return me.friends.includes(a.creator);
    if (a.access === 'testers') return isTester(a, me);   // testers.js
    return false;
  }
  noPlay(a) {
    const c = this.users.get(a.creator);
    if (a.review === 'pending') return 'This is waiting for a staff check.';
    if (a.review === 'rejected') return 'This didn\'t pass the staff check.';
    if (a.review === 'removed') return '[ Content Deleted ] This game has been deleted.';   // game-takedown.js
    if (a.kind === 'model') return 'This model is private.';
    if (a.kind === 'animation') return 'This animation is private.';
    if (a.kind === 'audio') return 'This sound is private.';
    if (a.kind === 'decal') return 'This decal is private.';
    if (a.access === 'testers') return 'This game is still being tested. Only the people ' + (c ? c.name : 'the creator') + ' picked can play it for now.';
    return a.access === 'friends' ? 'Only ' + (c ? c.name : 'the creator') + '\'s friends can play this game.' : 'This game is private.';
  }
  publicGroup(g) {
    const o = this.users.get(g.owner);
    return { id: g.id, name: g.name, description: g.description, owner: g.owner, ownerName: o ? o.name : '?',
      ownerVerified: !!o && this.isVerified(o), members: Object.keys(g.members).length, color: g.color, open: g.open,
      created: g.created, shout: (g.shout && g.shout.text) || '', lyreto: this.lyretoJson(g),
      icon: this.groupPicture(g.icon), banner: this.groupPicture(g.banner) };   // group-pages.js
  }
  groupsOf(id) { return [...this.groups.values()].filter((g) => g.members[id]); }
  ranksOf(g) { return Array.isArray(g.ranks) && g.ranks.length ? g.ranks : defaultRanks(); }
  // Someone's rank in a group (null = not in it). A rank that was deleted counts as Member.
  rankIn(g, userId) {
    const id = g.members[userId];
    if (!id) return null;
    const ranks = this.ranksOf(g);
    return ranks.find((r) => r.id === id) || ranks.find((r) => r.id === 'Member') || defaultRanks()[2];
  }
  groupCan(g, u, perm) { const r = this.rankIn(g, u.id); return !!r && (r.id === 'Owner' || r.perms.includes(perm)); }
  groupFunds(g) { return (g.ledger || []).reduce((n, e) => n + e[0], 0); }
  groupAdd(g, amount, reason, ref) {
    g.ledger = g.ledger || [];
    g.ledger.push([amount, reason, now(), ref]);
    if (g.ledger.length > kGroupLedger + 100) {
      const cut = g.ledger.length - kGroupLedger;
      const old = g.ledger.slice(0, cut).reduce((n, e) => n + e[0], 0);
      g.ledger = [[old, 'Earlier history', 0, 'carry'], ...g.ledger.slice(cut)];
    }
    this.saveGroup(g);
  }
  // The group a game (or one of its passes or products) belongs to, if any.
  groupFor(a) {
    const gameId = a.kind === 'game' ? a.id : (a.meta || {}).game;
    const game = gameId ? this.assets.get(gameId) : null;
    return game && game.group ? this.groups.get(game.group) || null : null;
  }
  // Pay the seller's share of a sale at this price: to the group when it's a group's game, else
  // to the creator. The rest is the fee (earnings.js counts both).
  paySeller(a, buyer, price, ref) {
    const seller = this.findUser(a.creator);
    if (!seller || seller === buyer) return;
    const { share, fee } = splitSale(price);
    this.recordEarning(a, share, fee);
    this.tally(a, 'fee', fee);
    const g = this.groupFor(a);
    if (g) {
      if (share > 0) this.groupAdd(g, share, buyer.name + ' bought ' + a.name, ref);
      this.tally(a, 'bolts', share);
      this.notify(seller, 'sale', buyer.name + ' bought ' + a.name + '. ' + share + ' Bolts went to ' + g.name + '.', a.id);
      return;
    }
    if (share > 0) this.add(seller, share, 'Sold ' + a.name, ref);
    this.tally(a, 'bolts', share);
    this.notify(seller, 'sale', buyer.name + ' bought ' + a.name + '. You got ' + share + ' Bolts.', a.id);
  }

  // --- checking a request (GbServer::checkRequest) ---
  checkRequest(req) {
    const opName = typeof req.op === 'string' ? req.op : '';
    const account = lower(typeof req.account === 'string' ? req.account : '');
    const nonce = typeof req.nonce === 'string' ? req.nonce : '';
    const time = typeof req.time === 'number' ? req.time : 0;
    const args = req.args && typeof req.args === 'object' && !Array.isArray(req.args) ? req.args : {};
    if (!opName || opName.length > 40) return { bad: fail('Unknown request.') };
    if (!isHex(account, 64, 64)) return { bad: fail('Missing account.') };
    if (!isHex(nonce, 8, 64)) return { bad: fail('Missing nonce.') };
    const t = now();
    if (Math.abs(t - time) > kMaxClockSkew)
      return { bad: fail('Your computer\'s clock is too far off from the server\'s. Fix the date and time and try again.') };
    if (!verify(account, requestText(opName, account, time, nonce, args), typeof req.sig === 'string' ? req.sig : ''))
      return { bad: fail('That request wasn\'t signed by its account.') };
    const key = account + nonce;
    try {
      this.sql.exec('INSERT INTO nonces (key, time) VALUES (?, ?)', key, t);
    } catch {
      return { bad: fail('That request was already sent once.') };
    }
    if (Math.random() < 0.01) this.sql.exec('DELETE FROM nonces WHERE time < ?', t - 2 * kMaxClockSkew);
    const owner = this.aliases.get(account);
    const me = owner ? this.users.get(owner) : this.user(account);
    if (!me) return { bad: fail('That account is gone.') };
    if (me.deleted) return { bad: fail('This account was deleted.') };
    if (!owner && me.keyRevoked)
      return { bad: fail('This device was logged out because the account\'s password was reset. Log in again with the new password.') };
    // (when they were last seen is only saved once a minute: online needs 150 seconds, and
    // writing the account on every request was most of a busy day's writes)
    if (t - (me.lastSeen || 0) >= 60) this.saveUser(me);
    me.lastSeen = t;
    if (me.banned && me.bannedUntil && t >= me.bannedUntil) {   // a timed ban is over
      me.banned = false;
      delete me.banReason; delete me.banNote; delete me.bannedAt; delete me.bannedUntil;
      this.saveUser(me);
    }
    // A banned account can only say hello (to see its ban screen) and appeal the ban.
    if (me.banned && opName !== 'hello' && opName !== 'appeal.send') return { bad: fail(banMessage(me)) };
    // (A game server machine's own account is never signed up, but staff are let in.)
    if (me.userId === 0 && opName !== 'hello' && opName !== 'ping' && !opName.startsWith('account.') && !GUEST_OK.has(opName) && !this.isStaff(me))
      return { bad: fail('Sign up or log in first.') };
    return { me, args, opName };
  }

  // Step 3 of the risk check: is this an expensive request someone's sending too often?
  // from: what worker/shield.js found out ({ ip, web, human, sitekey }), {} in the tests.
  // Returns { stop: reply } to refuse it, or { count() } to call once it's done (or {}).
  costlyCheck(opName, me, from) {
    // Signing up on the website needs the "are you a person?" check (once Turnstile is on).
    // ("Recover my account" too: it's the other way in without a password.)
    if ((opName === 'account.signup' || opName === 'account.recover.start') && from.web && from.sitekey && !from.human)
      return { stop: Object.assign(fail('Quick check that you\'re a person, then try again.'), { challenge: true, sitekey: from.sitekey }) };
    const rule = COSTLY[opName];
    if (!rule || this.isStaff(me)) return {};
    const t = now(), young = me.userId > 0 && t - (me.created || 0) < 86400;
    const [each, perIp, per] = rule;
    const counts = [['acct:' + me.id, each]];
    if (from.ip) counts.push(['ip:' + from.ip, perIp]);
    if (this.costly.size > 50000) for (const [k, c] of this.costly) if (t - c.start >= c.per) this.costly.delete(k);
    const counters = [];
    for (const [who, allowed] of counts) {
      const key = opName + '|' + who;
      let c = this.costly.get(key);
      if (!c || t - c.start >= per) { c = { start: t, n: 0, per }; this.costly.set(key, c); }
      if (c.n >= Math.max(1, young ? Math.floor(allowed / 2) : allowed)) {
        const wait = Math.max(1, Math.ceil((c.start + per - t) / 60));
        return { stop: Object.assign(fail('You\'re doing that too often. Try again in ' + wait + (wait === 1 ? ' minute.' : ' minutes.')), { slowDown: true }) };
      }
      counters.push(c);
    }
    return { count: () => { for (const c of counters) c.n++; } };
  }

  // Lightweight operator diagnostics. Never expose player records or raw SQL contents.
  databaseDiagnostics() {
    const tables = ['users', 'assets', 'groups', 'forum', 'meta', 'files', 'nonces', 'gamedata', 'pasttrades',
      'ai_training_preferences', 'ai_content_eligibility', 'ai_training_audit', 'ai_learning_signals', 'ai_dataset_screenings', 'ai_sessions', 'ai_memories', 'ai_memory_audit', 'ai_moderation_cases'];
    const counts = {};
    for (const table of tables) {
      const rows = this.sql.exec('SELECT COUNT(*) AS count FROM "' + table + '"').toArray?.()
        || Array.from(this.sql.exec('SELECT COUNT(*) AS count FROM "' + table + '"'));
      counts[table] = Number(rows[0]?.count || 0);
    }
    const pragma = (name) => {
      const rows = this.sql.exec('PRAGMA ' + name).toArray?.() || Array.from(this.sql.exec('PRAGMA ' + name));
      return Number(rows[0]?.[name] || 0);
    };
    return {
      databaseSizeBytes: Number(this.sql.databaseSize || 0),
      pageCount: pragma('page_count'),
      pageSizeBytes: pragma('page_size'),
      freePages: pragma('freelist_count'),
      tableRows: counts,
      totalRows: Object.values(counts).reduce((sum, n) => sum + n, 0),
      checkedAt: now(),
    };
  }

  // Create one transactionally consistent, compressed logical export. The hard size
  // ceiling prevents an unexpectedly large database from exhausting the DO's memory.
  async backupToR2() {
    const bucket = this.env.DB_BACKUPS;
    if (!bucket) throw new Error('DB_BACKUPS R2 binding is not configured.');
    const stats = this.databaseDiagnostics();
    const maxBytes = Number(this.env.DB_BACKUP_MAX_BYTES || 16777216);
    if (stats.databaseSizeBytes > maxBytes)
      throw new Error('Database is larger than the configured safe backup limit; increase it only after reviewing memory headroom.');

    const tableNames = ['users', 'assets', 'groups', 'forum', 'meta', 'files', 'nonces', 'gamedata', 'pasttrades',
      'ai_training_preferences', 'ai_content_eligibility', 'ai_training_audit', 'ai_learning_signals', 'ai_dataset_screenings', 'ai_sessions', 'ai_memories', 'ai_memory_audit', 'ai_moderation_cases'];
    const snapshot = this.ctx.storage.transactionSync(() => tableNames.map((table) => {
      const schemaRows = this.sql.exec('SELECT sql FROM sqlite_master WHERE type = ? AND name = ?', 'table', table).toArray?.()
        || Array.from(this.sql.exec('SELECT sql FROM sqlite_master WHERE type = ? AND name = ?', 'table', table));
      const rows = this.sql.exec('SELECT * FROM "' + table + '"').toArray?.()
        || Array.from(this.sql.exec('SELECT * FROM "' + table + '"'));
      return { name: table, schema: schemaRows[0]?.sql || null, rows: rows.map((row) => Object.fromEntries(
        Object.entries(row).map(([key, value]) => {
          if (value instanceof ArrayBuffer || ArrayBuffer.isView(value)) {
            const bytes = value instanceof ArrayBuffer ? new Uint8Array(value) : new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
            let binary = '';
            for (let i = 0; i < bytes.length; i += 0x8000) binary += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
            return [key, { $gbBinary: btoa(binary) }];
          }
          return [key, value];
        })
      )) };
    }));
    const payload = JSON.stringify({
      format: 'guts-and-bolts-sqlite-json-v1',
      createdAt: new Date().toISOString(),
      worker: 'project-guts-and-bolts',
      database: stats,
      tables: snapshot,
    });
    const bytes = new TextEncoder().encode(payload);
    const digest = await crypto.subtle.digest('SHA-256', bytes);
    const sha256 = Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, '0')).join('');
    const day = new Date().toISOString().slice(0, 10);
    const key = 'daily/' + day + '/database.json.gz';
    const compressed = new Blob([bytes]).stream().pipeThrough(new CompressionStream('gzip'));
    const object = await bucket.put(key, compressed, {
      httpMetadata: { contentType: 'application/gzip' },
      customMetadata: { sha256, format: 'guts-and-bolts-sqlite-json-v1', createdAt: new Date().toISOString() },
    });
    const manifest = {
      format: 'guts-and-bolts-backup-manifest-v1',
      key,
      createdAt: new Date().toISOString(),
      sha256,
      uncompressedBytes: bytes.byteLength,
      etag: object.etag,
      database: stats,
      tableRows: Object.fromEntries(snapshot.map((table) => [table.name, table.rows.length])),
    };
    await bucket.put('daily/' + day + '/manifest.json', JSON.stringify(manifest), {
      httpMetadata: { contentType: 'application/json' },
    });

    // Retain 35 daily snapshots. Only delete keys in our own daily/ namespace.
    const listing = await bucket.list({ prefix: 'daily/', limit: 1000 });
    const cutoff = Date.now() - 35 * 86400000;
    const expired = (listing.objects || []).filter((item) => {
      const date = /^daily\/(\d{4}-\d{2}-\d{2})\//.exec(item.key);
      return date && Date.parse(date[1] + 'T00:00:00Z') < cutoff;
    }).map((item) => item.key);
    if (expired.length) await bucket.delete(expired);
    return { ok: true, key, sha256, bytes: bytes.byteLength, rows: stats.totalRows, retainedDays: 35 };
  }

  handle(req, from = {}) {
    try {
      if (CONNECT_OPEN.has(req.op)) return this.connectOpen(req.op, req.args && typeof req.args === 'object' && !Array.isArray(req.args) ? req.args : {});
      const c = this.checkRequest(req);
      if (c.bad) return c.bad;
      const gate = this.costlyCheck(c.opName, c.me, from);
      if (gate.stop) return gate.stop;
      this.openGiftBoxes();
      this.finishAuctions();
      const reply = this.op(c.opName, c.me, c.args);
      if (reply && reply.ok && ACTIVE_OPS[c.opName]) this.markActive(c.me, ACTIVE_OPS[c.opName]);
      if (reply && typeof reply === 'object') Object.defineProperty(reply, 'moderationActor', { value: c.me, enumerable: false });
      // (who asked, for answers finished after a Supabase lookup; not sent back)
      if (reply && reply.supabase) Object.defineProperty(reply, 'asker', { value: c.me, enumerable: false });
      if (gate.count && (reply.ok || GUESSES.has(c.opName))) gate.count();
      return reply;
    } catch (e) {
      return fail('The server hit a problem: ' + (e && e.message || e));
    } finally {
      this.flush();
    }
  }


  // Durable Objects do not need waitUntil: pending I/O keeps the instance active.
  // Retain background moderation promises so they are observable and awaitable in tests.
  trackBackgroundTask(task, label = 'background task') {
    let tracked;
    tracked = Promise.resolve(task)
      .catch((error) => console.log(label + ' failed: ' + (error && error.message || error)))
      .finally(() => this.backgroundTasks.delete(tracked));
    this.backgroundTasks.add(tracked);
    return tracked;
  }

  // Fyxa moderation: Llama Guard is advisory; it never bans users or removes content.
  async scanModerationSubmission(req, actor, answer) {
    if (!actor || !actor.id || !req || !req.args || !answer || !answer.ok) return;
    const args = req.args, op = String(req.op || ''), fields = [];
    let sourceType = '', sourceId = '', manualReviewReason = '';
    const assetWrite = op === 'upload' || op === 'update';
    const sourceAsset = op === 'upload'
      ? (this.assets.get(String(answer.asset && answer.asset.id || '')) || answer.asset || null)
      : assetWrite ? this.assets.get(String(args.id || '')) : null;
    const assetKind = String(sourceAsset && sourceAsset.kind || args.kind || '');
    if (assetWrite) {
      sourceType = 'asset'; sourceId = String(sourceAsset && sourceAsset.id || args.id || '');
      fields.push(['asset name', args.name || sourceAsset && sourceAsset.name], ['asset description', args.description || sourceAsset && sourceAsset.description]);
      const meta = args.meta && typeof args.meta === 'object' ? args.meta
        : sourceAsset && sourceAsset.meta && typeof sourceAsset.meta === 'object' ? sourceAsset.meta : {};
      for (const key of ['alt', 'caption', 'title', 'description', 'author', 'license', 'source']) fields.push([key, meta[key]]);
      if (assetKind === 'audio') fields.push(['audio upload', 'Audio requires a media-specific moderation pass; route to manual staff review.']);
      if (['game', 'model', 'plugin', 'animation', 'gear', 'accessory', 'bundle', 'bodypart'].includes(assetKind)) {
        try {
          const encoded = str(args, 'data').replace(/^data:[^,]+,/, '');
          const bytes = b64ToBytes(encoded);
          const raw = new TextDecoder('utf-8', { fatal: false }).decode(bytes.slice(0, 180000));
          const parsed = JSON.parse(raw); let budget = 5000;
          const geometryKey = /(vertices|positions|indices|triangles|faces|normals|uvs|weights|mesh|geometry|vertexdata|indexdata|vertexbuffer|indexbuffer|submesh|morphtarget|morph|skeleton|bonedata|boneweights|skinweights|skinning|texture|imagedata|image|bitmap|pixels|rgba|binary|blob|buffer|filedata|base64)/i;
          const walk = (value, key = '') => {
            if (budget <= 0) return;
            const opaqueGeometry = geometryKey.test(key) && (
              Array.isArray(value) ? value.length > 0
                : !!value && typeof value === 'object'
                  ? true : typeof value === 'string' && value.length > 64
            );
            if (opaqueGeometry) {
              manualReviewReason = 'This upload contains 3D mesh, geometry, or embedded media data that the text and image scanners cannot semantically inspect.';
              return;
            }
            if (typeof value === 'string' && /name|title|text|message|description|caption|label|value|prompt|dialog|script|source|code/i.test(key)) {
              const part = value.slice(0, Math.min(500, budget));
              if (part.trim()) { fields.push([key || 'uploaded text', part]); budget -= part.length; }
            } else if (Array.isArray(value)) for (const item of value.slice(0, 100)) walk(item, key);
            else if (value && typeof value === 'object') for (const [k, v] of Object.entries(value).slice(0, 200)) walk(v, k);
          }; walk(parsed);
        } catch {
          manualReviewReason = 'This upload is opaque or not parseable as supported text data; manual review is required.';
        }
      }
    } else if (op === 'game.settings') { sourceType = 'asset'; sourceId = String(args.id || ''); fields.push(['game name', args.name], ['game description', args.description]);
    } else if (op === 'gamebadge.create') { sourceType = 'asset'; sourceId = String(args.game || ''); fields.push(['game badge name', args.name], ['game badge description', args.description]);
    } else if (op === 'wall.post') { sourceType = 'profile'; sourceId = String(args.id || ''); fields.push(['profile wall post', args.text]);
    } else if (op === 'comments.post') { sourceType = 'comment'; sourceId = String(args.game || ''); fields.push(['comment', args.text]);
    } else if (op === 'forum.post') { sourceType = 'forum_thread'; sourceId = String(answer.thread && answer.thread.id || ''); fields.push(['thread title', args.title], ['forum post', args.text], ['forum poll', pollWords(args.poll)]);
    } else if (op === 'forum.reply') { sourceType = 'forum_reply'; sourceId = String(args.thread || ''); fields.push(['forum reply', args.text]);
    } else if (op === 'message.send') { sourceType = 'private_message'; sourceId = String(args.to || ''); fields.push(['message subject', args.subject], ['private message', args.body]);
    } else if (op === 'party.send') { sourceType = 'party_chat'; sourceId = String(args.id || ''); fields.push(['party message', args.body]);
    } else if (op === 'groups.create') { sourceType = 'group'; sourceId = String(answer.group && answer.group.id || ''); fields.push(['group name', args.name], ['group description', args.description]);
    } else if (op === 'groups.post') { sourceType = 'group_post'; sourceId = String(args.id || ''); fields.push(['group wall post', args.text], ['group poll', pollWords(args.poll)]);
    } else if (op === 'groups.shout' || op === 'groups.wall.post') { sourceType = 'group_post'; sourceId = String(args.id || ''); fields.push(['group shout', args.text]);
    } else if (op === 'groups.channelSend' || op === 'groups.channelEditMessage') { sourceType = 'group_chat'; sourceId = String(args.id || '') + '/' + String(args.channel || ''); fields.push(['group channel message', args.text]);
    } else if (op === 'groups.announce') { sourceType = 'group_post'; sourceId = String(args.id || ''); fields.push(['group announcement title', args.title], ['group announcement', args.text]);
    } else if (op === 'groups.edit') { sourceType = 'group'; sourceId = String(args.id || ''); fields.push(['group description', args.description]);
    } else if (op === 'updates.post') { sourceType = 'platform_update'; sourceId = String(answer.update && answer.update.id || ''); fields.push(['update title', args.name], ['update summary', args.summary], ['update notes', Array.isArray(args.items) ? args.items.join('\n') : '']);
    } else if (op === 'profile.set') { sourceType = 'profile'; sourceId = actor.id; fields.push(['profile about', args.blurb], ['profile status', args.status]);
    } else if (op === 'gamelog.post') { sourceType = 'game_update'; sourceId = String(args.id || ''); fields.push(['game update title', args.title], ['game update text', args.text]);
    } else if (op === 'art.post') { sourceType = 'art'; sourceId = String(answer.piece && answer.piece.id || ''); fields.push(['art title', args.title], ['art description', args.text], ['art tags', Array.isArray(args.tags) ? args.tags.join(' ') : args.tags]);
    } else if (op === 'video.start' || op === 'video.edit') { sourceType = 'video'; sourceId = String(answer.video && answer.video.id || ''); fields.push(['video title', args.title], ['video description', args.text], ['video tags', Array.isArray(args.tags) ? args.tags.join(' ') : args.tags]);
    } else if (op === 'video.comment') { sourceType = 'video_comment'; sourceId = String(args.id || ''); fields.push(['video comment', args.text]);
    } else if (op === 'video.playlistMake' || op === 'video.playlistEdit') { sourceType = 'video_playlist'; sourceId = String(answer.playlist && answer.playlist.id || ''); fields.push(['playlist name', args.title], ['playlist description', args.text]);
    } else if (op === 'calendar.make' || op === 'calendar.edit') { sourceType = 'calendar_event'; sourceId = String(answer.event && answer.event.id || ''); fields.push(['event title', args.title], ['event description', args.text]);
    } else if (op === 'image.upload') { sourceType = 'image'; sourceId = String(answer.image && answer.image.id || ''); fields.push(['image title', args.title || 'Untitled picture']);
    } else if ((op === 'board.set' || op === 'board.card' || op === 'board.column') && answer.board && answer.board.visibility !== 'private') {
      sourceType = 'board'; sourceId = String(answer.board.id || '');   // (boards.js: only boards other people can see)
      fields.push(['board title', args.title], ['board text', args.text], ['board checklist', Array.isArray(args.checks) ? args.checks.map((x) => x && x.text).join('\n') : '']);
    } else if (op === 'paste.make') { sourceType = 'paste'; sourceId = String(answer.paste && answer.paste.id || ''); fields.push(['paste title', args.title], ['paste text', typeof args.text === 'string' ? args.text.slice(0, 6000) : '']);
    } else if ((op === 'academy.publish' && args.on !== false) || (op === 'academy.save' && answer.course && answer.course.published)) {
      const c = this.courses && this.courses.get(String(answer.course && answer.course.id || ''));
      if (!c) return;
      sourceType = 'course'; sourceId = c.id;
      fields.push(['course title', c.title], ['course summary', c.summary], ['course lessons', c.lessons.map((l) => l.title + '\n' + l.text).join('\n\n').slice(0, 6000)]);
    } else if (op === 'chat.translate') { sourceType = 'game_chat'; sourceId = String(args.game || ''); fields.push(['game chat line', args.text]);
    } else return;
    let content = fields.map(([label, value]) => typeof value === 'string' && value.trim() ? label + ': ' + value.trim() : '').filter(Boolean).join('\n').slice(0, 7000);
    // A payload-only update can still require manual review even when it has no text fields.
    if (!content && manualReviewReason) content = '[Uninspected asset payload requires manual review]';
    if (!content) return;
    let categories = [], scanner = 'llama-guard-3-8b', unsafe = false;
    if (!this.env.AI) { scanner = 'ai-binding-unavailable'; categories = ['SCAN_UNAVAILABLE']; unsafe = true; }
    else try {
      const result = await this.env.AI.run('@cf/meta/llama-guard-3-8b', { messages: [{ role: 'user', content }], max_tokens: 128, temperature: 0 });
      const response = result && result.response;
      if (response && typeof response === 'object' && typeof response.safe === 'boolean') {
        unsafe = response.safe === false;
        categories = Array.isArray(response.categories) ? response.categories.filter((x) => /^S(?:[1-9]|1[0-4])$/.test(x)).slice(0, 14) : [];
      } else if (typeof response === 'string' && /^\s*unsafe\b/i.test(response)) {
        unsafe = true;
        categories = [...new Set((response.match(/\bS(?:[1-9]|1[0-4])\b/g) || []))].slice(0, 14);
      } else if (typeof response === 'string' && /^\s*safe\b/i.test(response)) {
        unsafe = false;
        categories = [];
      } else {
        scanner = 'llama-guard-3-8b-unstructured';
        categories = ['SCAN_UNAVAILABLE'];
        unsafe = true;
      }
    } catch (error) { scanner = 'llama-guard-3-8b-error'; categories = ['SCAN_UNAVAILABLE']; unsafe = true; }
    if (assetWrite && assetKind === 'audio') {
      const meta = args.meta && typeof args.meta === 'object' ? args.meta
        : sourceAsset && sourceAsset.meta && typeof sourceAsset.meta === 'object' ? sourceAsset.meta : {};
      const ext = String(meta.ext || '').toLowerCase();
      const mime = ext === 'wav' ? 'audio/wav' : ext === 'ogg' ? 'audio/ogg' : ext === 'm4a' ? 'audio/mp4'
        : ext === 'mp3' ? 'audio/mpeg' : ext === 'flac' ? 'audio/flac' : '';
      const encoded = str(args, 'data').replace(/^data:[^,]+,/, '');
      if (mime && encoded && encoded.length <= 5000000) {
        try {
          const bytes = b64ToBytes(encoded);
          const transcription = await this.env.AI.run('@cf/deepgram/nova-3', {
            audio: { body: bytes, contentType: mime }, mip_opt_out: true, detect_language: true, punctuate: true,
          });
          const transcript = String(transcription && (transcription.text
            || transcription.results && transcription.results.channels && transcription.results.channels[0]
              && transcription.results.channels[0].alternatives && transcription.results.channels[0].alternatives[0]
              && transcription.results.channels[0].alternatives[0].transcript) || '').slice(0, 5000);
          if (transcript) {
            fields.push(['audio transcript', transcript]);
            content = (content + '\nAudio transcript: ' + transcript).slice(0, 7000);
            scanner += '+nova-3';
            // Re-run the safety classifier against the transcript, not the opaque audio bytes.
            const audioGuard = await this.env.AI.run('@cf/meta/llama-guard-3-8b', {
              messages: [{ role: 'user', content: 'Audio transcript:\n' + transcript }], max_tokens: 128, temperature: 0,
            });
            const audioResponse = audioGuard && audioGuard.response;
            if (audioResponse && typeof audioResponse === 'object' && typeof audioResponse.safe === 'boolean') {
              if (audioResponse.safe === false) {
                unsafe = true;
                categories.push(...(Array.isArray(audioResponse.categories) ? audioResponse.categories.filter((x) => /^S(?:[1-9]|1[0-4])$/.test(x)) : []));
              }
            } else if (typeof audioResponse === 'string' && /^\s*unsafe\b/i.test(audioResponse)) {
              unsafe = true;
              categories.push(...new Set(audioResponse.match(/\bS(?:[1-9]|1[0-4])\b/g) || []));
            } else if (!(typeof audioResponse === 'string' && /^\s*safe\b/i.test(audioResponse))) {
              categories.push('AUDIO_SCAN_UNAVAILABLE');
              scanner += '+audio-guard-unstructured';
              unsafe = true;
            }
          } else { categories.push('AUDIO_SCAN_UNAVAILABLE'); scanner += '+nova-3-empty'; unsafe = true; }
        } catch (error) { categories.push('AUDIO_SCAN_UNAVAILABLE'); scanner += '+nova-3-error'; unsafe = true; }
      } else { categories.push('AUDIO_REVIEW_REQUIRED'); scanner += '+audio-manual-review'; unsafe = true; }
    }
    // Supported image uploads receive a vision-language screening pass; failures are sent to staff.
    if ((assetWrite && ['decal', 'face', 'tshirt', 'shirt', 'pants'].includes(assetKind)) || op === 'art.post' || op === 'image.upload') {
      // (image.js: big pictures are looked at through their small preview, which the website always makes as a JPEG)
      const viaThumb = op === 'image.upload' && !!str(args, 'thumb') && str(args, 'data').length > 600000;
      const meta = viaThumb ? { ext: 'jpg' } : op === 'image.upload' ? { ext: answer.image && answer.image.type }
        : op === 'art.post' ? { ext: answer.piece && answer.piece.type } : args.meta && typeof args.meta === 'object' ? args.meta
        : sourceAsset && sourceAsset.meta && typeof sourceAsset.meta === 'object' ? sourceAsset.meta : {};
      const ext = String(meta.ext || '').toLowerCase();
      const mime = ext === 'jpg' || ext === 'jpeg' ? 'image/jpeg' : ext === 'webp' ? 'image/webp' : ext === 'gif' ? 'image/gif' : 'image/png';
      const encoded = str(args, viaThumb ? 'thumb' : 'data').replace(/^data:[^,]+,/, '');
      if (encoded && encoded.length <= 600000) {
        try {
          const vision = await this.env.AI.run('@cf/moondream/moondream3.1-9B-A2B', {
            task: 'query', image: 'data:' + mime + ';base64,' + encoded,
            question: 'Review this user-uploaded image for clear Guts&Bolts platform safety violations: nudity or sexual content, sexualized depictions of minors, graphic violence, hateful or extremist symbols, self-harm instructions, personal information, or obvious impersonation of official platform branding. Do not infer a person\'s age or identity from appearance. Return only JSON with keys flag (boolean), category (short string), and reason (brief visible evidence). Flag only clear evidence; otherwise flag false.',
            reasoning: false, temperature: 0, max_tokens: 180, stream: false,
          });
          const rawVision = String(vision && (vision.answer || vision.response) || '');
          let parsedVision = null;
          try { parsedVision = JSON.parse(rawVision); } catch {
            const match = rawVision.match(/\{[\s\S]*\}/);
            if (match) try { parsedVision = JSON.parse(match[0]); } catch { /* unstructured answer is not an automatic flag */ }
          }
          if (parsedVision && parsedVision.flag === true) {
            const category = String(parsedVision.category || 'content').toUpperCase().replace(/[^A-Z0-9_]/g, '').slice(0, 32);
            categories.push('VISION_' + (category || 'REVIEW'));
            const visualReason = cleanText(String(parsedVision.reason || ''), 300, true);
            if (visualReason) content = (content + '\nVision review: ' + visualReason).slice(0, 7000);
            scanner += '+moondream';
            unsafe = true;
          } else if (!parsedVision || typeof parsedVision.flag !== 'boolean') {
            categories.push('VISION_SCAN_UNAVAILABLE');
            scanner += '+moondream-unstructured';
            unsafe = true;
          }
        } catch (error) {
          categories.push('VISION_SCAN_UNAVAILABLE'); scanner += '+moondream-error'; unsafe = true;
        }
      } else {
        categories.push('VISION_SCAN_UNAVAILABLE'); scanner += '+vision-input-unavailable'; unsafe = true;
      }
    }
    if (manualReviewReason) {
      categories.push('GEOMETRY_REVIEW_REQUIRED');
      scanner += '+manual-geometry-review';
      unsafe = true;
      content = (content + '\nManual review: ' + manualReviewReason).slice(0, 7000);
    }
    if (!unsafe) return;
    categories = [...new Set(categories)].slice(0, 16);
    const severity = categories.includes('S4') || categories.some((x) => /VISION_.*(?:S4|MINOR|CHILD)/i.test(x)) ? 'critical'
      : categories.some((x) => ['S10', 'S11', 'S12'].includes(x) || /VISION_.*(?:SEXUAL|NUDITY|SELF_HARM|HATE|EXTREMIST)/i.test(x)) ? 'high'
      : categories.some((x) => ['S1', 'S2', 'S3', 'S7', 'S8', 'S9'].includes(x) || /VISION_.*(?:VIOLENCE|CRIME|PRIVACY|PERSONAL|WEAPON)/i.test(x)) ? 'medium' : 'review';
    const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode([sourceType, sourceId, actor.id, content].join('\n')));
    const fingerprint = hexOf(new Uint8Array(digest));
    const existing = [...this.sql.exec('SELECT id, categories, severity, status FROM ai_moderation_cases WHERE fingerprint = ?', fingerprint)][0];
    const createdAt = now();
    if (existing) {
      let previousCategories = [];
      try { const parsed = JSON.parse(existing.categories); previousCategories = Array.isArray(parsed) ? parsed : []; } catch { /* keep the new model signals */ }
      const mergedCategories = [...new Set([...previousCategories, ...categories])].slice(0, 16);
      const rank = { critical: 0, high: 1, medium: 2, review: 3 };
      const strongestSeverity = (rank[existing.severity] ?? 3) <= (rank[severity] ?? 3) ? existing.severity : severity;
      this.sql.exec(`UPDATE ai_moderation_cases SET categories = ?, severity = ?, scanner = ?, excerpt = ?,
        occurrences = occurrences + 1, last_seen_at = ?, status = 'open',
        reviewed_by = NULL, reviewed_at = NULL, outcome = NULL, staff_note = NULL WHERE id = ?`,
        JSON.stringify(mergedCategories), strongestSeverity, scanner, content.slice(0, 1200), createdAt, existing.id);
    } else {
      this.sql.exec(`INSERT INTO ai_moderation_cases
        (id, fingerprint, source_type, source_id, author_id, categories, severity, scanner, excerpt, status, created_at, occurrences, last_seen_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 'open', ?, 1, ?)`,
        'fyxa-' + randomHex(8), fingerprint, sourceType, sourceId, actor.id, JSON.stringify(categories), severity, scanner,
        content.slice(0, 1200), createdAt, createdAt);
    }
  }

  aiModerationQueue(limit = 100, offset = 0) {
    // Keep unresolved cases available to staff; expire reviewed evidence after 180 days.
    this.sql.exec('DELETE FROM ai_moderation_cases WHERE status = ? AND reviewed_at < ?', 'closed', now() - 180 * 86400);
    const totalRow = [...this.sql.exec("SELECT COUNT(*) AS count FROM ai_moderation_cases WHERE status = 'open'")][0];
    const total = Number(totalRow && totalRow.count || 0);
    const safeLimit = clamp(limit, 1, 100), safeOffset = Math.max(0, Math.trunc(offset) || 0);
    const items = [];
    for (const row of this.sql.exec(`SELECT id, source_type, source_id, author_id, categories, severity, scanner, excerpt, status, created_at, occurrences, last_seen_at
      FROM ai_moderation_cases WHERE status = 'open'
      ORDER BY CASE severity WHEN 'critical' THEN 0 WHEN 'high' THEN 1 WHEN 'medium' THEN 2 ELSE 3 END, last_seen_at DESC, created_at DESC LIMIT ? OFFSET ?`, safeLimit, safeOffset)) {
      const author = this.users.get(row.author_id); let categories = [];
      try { categories = JSON.parse(row.categories); } catch { categories = []; }
      const asset = row.source_type === 'asset' ? this.assets.get(row.source_id) : null;
      const group = row.source_type === 'group' || row.source_type === 'group_post' ? this.groups.get(row.source_id) : null;
      const thread = row.source_type === 'forum_thread' || row.source_type === 'forum_reply' ? this.forum.get(row.source_id) : null;
      items.push({ id: row.id, sourceType: row.source_type, sourceId: row.source_id, authorId: row.author_id,
        sourceName: asset ? asset.name : group ? group.name : thread ? thread.title : '',
        assetKind: asset ? asset.kind : '', author: author ? this.publicUser(author) : null,
        categories, severity: row.severity, scanner: row.scanner, excerpt: row.excerpt,
        status: row.status, createdAt: Number(row.created_at || 0),
        occurrences: Number(row.occurrences || 1), lastSeenAt: Number(row.last_seen_at || row.created_at || 0) });
    }
    return { items, total, limit: safeLimit, offset: safeOffset };
  }

  // --- Fyxa AI data preferences and purpose-specific content eligibility -----------------
  // All preference and eligibility writes are synchronous SQLite operations. User-supplied
  // rights attestations are never treated as verified rights; staff review is a separate gate.
  aiPreferencesFor(accountId) {
    for (const r of this.sql.exec('SELECT * FROM ai_training_preferences WHERE account_id = ?', accountId)) {
      return {
        trainingEnabled: !!r.training_enabled, referenceEnabled: !!r.reference_enabled,
        policyVersion: r.policy_version, noticeVersion: r.notice_version, consentMethod: r.consent_method,
        currentPolicyVersion: FYXA_AI_POLICY_VERSION, currentNoticeVersion: FYXA_AI_NOTICE_VERSION,
        updatedAt: Number(r.updated_at || 0), effectiveAt: Number(r.effective_at || 0),
      };
    }
    // Nothing chosen yet: training is on (opt-out) for signed-up accounts, reference is off (opt-in).
    const u = this.users.get(accountId);
    const signedUp = !!(u && u.userId > 0);
    return { trainingEnabled: signedUp, referenceEnabled: false, policyVersion: FYXA_AI_POLICY_VERSION,
      noticeVersion: '', consentMethod: signedUp ? 'default_opt_out' : 'none', currentPolicyVersion: FYXA_AI_POLICY_VERSION,
      currentNoticeVersion: FYXA_AI_NOTICE_VERSION, updatedAt: 0, effectiveAt: 0, trainingDefault: true };
  }

  // Should this account's uploads be tracked for Fyxa at all? (Guests never.)
  aiAccountUsesAi(accountId) {
    const u = this.users.get(accountId);
    if (!u || u.userId <= 0) return false;
    const prefs = this.aiPreferencesFor(accountId);
    return prefs.trainingEnabled || prefs.referenceEnabled;
  }

  aiAudit(me, eventType, contentId, details) {
    this.sql.exec('INSERT INTO ai_training_audit (id, account_id, content_id, event_type, details, created_at) VALUES (?, ?, ?, ?, ?, ?)',
      randomHex(16), me.id, contentId || null, eventType, JSON.stringify(details || {}), now());
  }

  aiAssetFingerprint(asset) {
    return JSON.stringify([asset.creator, asset.kind, asset.access || 'public', asset.review || '',
      !!asset.exclusive, !!asset.promoOnly]);
  }

  aiContentRow(contentId) {
    for (const r of this.sql.exec('SELECT * FROM ai_content_eligibility WHERE content_id = ?', contentId)) return r;
    return null;
  }

  aiContentResult(asset, row) {
    const ownerMismatch = !!(row && row.owner_id !== asset.creator);
    const currentRow = ownerMismatch ? null : row;
    const prefs = this.aiPreferencesFor(asset.creator);
    const isPublic = (asset.access || 'public') === 'public';
    const restricted = !!(asset.review || asset.exclusive || asset.promoOnly);
    const rightsAttested = !!(currentRow && currentRow.rights_attested);
    const rightsStatus = currentRow ? currentRow.rights_status : 'unverified';
    const owner = this.users.get(asset.creator);
    const baseReason = prefs.consentMethod === 'account_deleted' ? 'account_deleted'
      : !owner || owner.userId <= 0 ? 'not_signed_up'
      : ownerMismatch ? 'owner_changed'
      : !isPublic ? 'not_public' : restricted ? 'content_restricted'
      : !rightsAttested ? 'rights_not_attested' : rightsStatus === 'rejected' ? 'rights_rejected'
      : rightsStatus !== 'approved' ? 'rights_pending_review' : '';
    const trainingChoice = currentRow ? Number(currentRow.training_choice) : 0;
    const referenceChoice = currentRow ? Number(currentRow.reference_choice) : 0;
    const noticeCurrent = prefs.policyVersion === FYXA_AI_POLICY_VERSION && prefs.noticeVersion === FYXA_AI_NOTICE_VERSION;
    // Training is opt-out, so it doesn't wait for a notice to be accepted; reference (opt-in) does.
    const trainingReason = baseReason || !prefs.trainingEnabled ? (baseReason || 'account_training_disabled')
      : trainingChoice === -1 ? 'content_excluded' : '';
    const referenceReason = baseReason || !prefs.referenceEnabled ? (baseReason || 'account_reference_disabled')
      : !noticeCurrent ? 'notice_outdated' : referenceChoice === -1 ? 'content_excluded' : '';
    return {
      contentId: asset.id, contentType: String(asset.kind || 'unknown'),
      trainingChoice: trainingChoice === 1 ? 'include' : trainingChoice === -1 ? 'exclude' : 'inherit',
      referenceChoice: referenceChoice === 1 ? 'include' : referenceChoice === -1 ? 'exclude' : 'inherit',
      rightsAttested, rightsStatus, privacyStatus: isPublic ? 'public' : 'private',
      trainingEligible: !trainingReason, referenceEligible: !referenceReason,
      trainingExclusionReason: trainingReason || null, referenceExclusionReason: referenceReason || null,
      policyVersion: currentRow ? currentRow.policy_version : FYXA_AI_POLICY_VERSION,
      updatedAt: Number(currentRow && currentRow.updated_at || 0),
    };
  }

  aiRecomputeContentEligibility(contentId) {
    const asset = this.assets.get(contentId);
    const row = this.aiContentRow(contentId);
    if (!asset || !row) return null;
    const state = this.aiContentResult(asset, row);
    this.sql.exec(`UPDATE ai_content_eligibility SET privacy_status = ?, training_eligible = ?, reference_eligible = ?,
      training_exclusion_reason = ?, reference_exclusion_reason = ?, policy_version = ?, updated_at = ? WHERE content_id = ?`,
      state.privacyStatus, state.trainingEligible ? 1 : 0, state.referenceEligible ? 1 : 0,
      state.trainingExclusionReason || '', state.referenceExclusionReason || '', FYXA_AI_POLICY_VERSION, now(), contentId);
    return state;
  }

  aiEnsureContentEligibility(asset) {
    if (!asset || !this.aiAccountUsesAi(asset.creator)) return null;
    const t = now();
    const existing = this.aiContentRow(asset.id);
    if (existing && existing.owner_id !== asset.creator) {
      this.sql.exec(`UPDATE ai_content_eligibility SET owner_id = ?, content_type = ?, training_choice = 0, reference_choice = 0,
        rights_attested = 0, rights_status = 'unverified', privacy_status = ?, training_eligible = 0, reference_eligible = 0,
        training_exclusion_reason = 'rights_not_attested', reference_exclusion_reason = 'rights_not_attested',
        policy_version = ?, updated_at = ? WHERE content_id = ?`,
        asset.creator, String(asset.kind || 'unknown'), (asset.access || 'public') === 'public' ? 'public' : 'private',
        FYXA_AI_POLICY_VERSION, t, asset.id);
    } else {
      this.sql.exec(`INSERT OR IGNORE INTO ai_content_eligibility
        (content_id, owner_id, content_type, training_choice, reference_choice, rights_attested, rights_status,
         privacy_status, training_eligible, reference_eligible, training_exclusion_reason, reference_exclusion_reason,
         policy_version, updated_at)
        VALUES (?, ?, ?, 0, 0, 0, 'unverified', ?, 0, 0, 'rights_not_attested', 'rights_not_attested', ?, ?)`,
        asset.id, asset.creator, String(asset.kind || 'unknown'), (asset.access || 'public') === 'public' ? 'public' : 'private',
        FYXA_AI_POLICY_VERSION, t);
    }
    this.aiTrackedContent.add(asset.id);
    this.aiEligibilityFingerprint.set(asset.id, this.aiAssetFingerprint(asset));
    return this.aiRecomputeContentEligibility(asset.id);
  }

  aiRecomputeAccountEligibility(accountId) {
    const prefs = this.aiPreferencesFor(accountId);
    if (prefs.trainingEnabled || prefs.referenceEnabled) {
      for (const asset of this.assets.values()) {
        const row = this.aiContentRow(asset.id);
        if (asset.creator === accountId && (!row || row.owner_id !== accountId)) this.aiEnsureContentEligibility(asset);
      }
    }
    const ids = [];
    for (const r of this.sql.exec('SELECT content_id FROM ai_content_eligibility WHERE owner_id = ?', accountId)) ids.push(r.content_id);
    for (const id of ids) this.aiRecomputeContentEligibility(id);
  }

  aiMemoryAudit(me, eventType, resourceType, resourceId, details = {}) {
    this.sql.exec('INSERT INTO ai_memory_audit (id, account_id, event_type, resource_type, resource_id, details, created_at) VALUES (?, ?, ?, ?, ?, ?, ?)',
      randomHex(16), me.id, eventType, resourceType, resourceId, JSON.stringify(details), now());
    this.sql.exec('DELETE FROM ai_memory_audit WHERE account_id = ? AND id NOT IN (SELECT id FROM ai_memory_audit WHERE account_id = ? ORDER BY created_at DESC LIMIT 1000)',
      me.id, me.id);
  }

  aiOp(name, me, args) {
    if (me.userId <= 0) return fail('Sign up or log in first.');

    // Conversation metadata and user-controlled memory are operational data, not model-training consent.
    // Every lookup is scoped to the authenticated account; project IDs are opaque namespace labels.
    if (name === 'ai.sessions.create') {
      const count = Array.from(this.sql.exec('SELECT COUNT(*) AS count FROM ai_sessions WHERE account_id = ?', me.id));
      if (Number(count[0]?.count || 0) >= 200) return fail('You have reached the conversation limit. Delete an older conversation first.');
      const title = cleanText(str(args, 'title'), 120) || 'New conversation';
      const projectId = cleanText(str(args, 'projectId'), 128) || null;
      const id = randomHex(16), t = now();
      this.sql.exec('INSERT INTO ai_sessions (id, account_id, project_id, title, status, created_at, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?)',
        id, me.id, projectId, title, 'active', t, t);
      this.aiMemoryAudit(me, 'session.created', 'session', id, { projectId });
      return okay({ session: { id, projectId, title, status: 'active', createdAt: t, updatedAt: t } });
    }
    if (name === 'ai.sessions.list') {
      const projectId = cleanText(str(args, 'projectId'), 128);
      const limit = clamp(num(args, 'limit') || 30, 1, 50);
      const offset = Math.max(0, Math.min(10000, num(args, 'offset')));
      const rows = Array.from(projectId
        ? this.sql.exec('SELECT id, project_id, title, status, created_at, updated_at FROM ai_sessions WHERE account_id = ? AND project_id = ? ORDER BY updated_at DESC LIMIT ? OFFSET ?', me.id, projectId, limit, offset)
        : this.sql.exec('SELECT id, project_id, title, status, created_at, updated_at FROM ai_sessions WHERE account_id = ? ORDER BY updated_at DESC LIMIT ? OFFSET ?', me.id, limit, offset));
      return okay({ sessions: rows.map((r) => ({ id: r.id, projectId: r.project_id, title: r.title, status: r.status,
        createdAt: Number(r.created_at), updatedAt: Number(r.updated_at) })) });
    }
    if (name === 'ai.sessions.get') {
      const id = str(args, 'sessionId');
      const rows = id ? Array.from(this.sql.exec('SELECT id, project_id, title, status, created_at, updated_at FROM ai_sessions WHERE id = ? AND account_id = ?', id, me.id)) : [];
      if (!rows.length) return fail('That conversation was not found.');
      const r = rows[0];
      return okay({ session: { id: r.id, projectId: r.project_id, title: r.title, status: r.status,
        createdAt: Number(r.created_at), updatedAt: Number(r.updated_at) } });
    }
    if (name === 'ai.sessions.delete') {
      const id = str(args, 'sessionId');
      const rows = id ? Array.from(this.sql.exec('SELECT id FROM ai_sessions WHERE id = ? AND account_id = ?', id, me.id)) : [];
      if (!rows.length) return fail('That conversation was not found.');
      this.sql.exec('DELETE FROM ai_memories WHERE account_id = ? AND source_session_id = ?', me.id, id);
      this.sql.exec('DELETE FROM ai_sessions WHERE id = ? AND account_id = ?', id, me.id);
      this.aiMemoryAudit(me, 'session.deleted', 'session', id);
      return okay({ deleted: true });
    }
    if (name === 'ai.memory.create') {
      const count = Array.from(this.sql.exec('SELECT COUNT(*) AS count FROM ai_memories WHERE account_id = ?', me.id));
      if (Number(count[0]?.count || 0) >= 500) return fail('You have reached the memory limit. Delete an older memory first.');
      const content = cleanText(str(args, 'content'), 4300, true);   // notes keep their lines (Studio: title, then the note)
      if (!content) return fail('Memory content is required.');
      const types = ['user', 'feedback', 'project', 'reference', 'preference'];
      const memoryType = str(args, 'memoryType') || 'project';
      if (!types.includes(memoryType)) return fail('Choose a supported memory type.');
      const projectId = cleanText(str(args, 'projectId'), 128) || null;
      const sourceSessionId = str(args, 'sourceSessionId') || null;
      if (sourceSessionId && !Array.from(this.sql.exec('SELECT id FROM ai_sessions WHERE id = ? AND account_id = ?', sourceSessionId, me.id)).length)
        return fail('That conversation was not found.');
      const tags = Array.isArray(args.tags) ? [...new Set(args.tags.filter((x) => typeof x === 'string')
        .map((x) => cleanText(x, 32)).filter(Boolean))].slice(0, 10) : [];
      const importance = clamp(Number.isFinite(args.importance) ? Math.round(args.importance) : 3, 1, 5);
      const id = randomHex(16), t = now();
      this.sql.exec('INSERT INTO ai_memories (id, account_id, project_id, memory_type, content, tags, importance, source_session_id, created_at, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)',
        id, me.id, projectId, memoryType, content, JSON.stringify(tags), importance, sourceSessionId, t, t);
      this.aiMemoryAudit(me, 'memory.created', 'memory', id, { memoryType, projectId });
      return okay({ memory: { id, projectId, memoryType, content, tags, importance, sourceSessionId, createdAt: t, updatedAt: t } });
    }
    if (name === 'ai.memory.list') {
      const projectId = cleanText(str(args, 'projectId'), 128);
      const memoryType = str(args, 'memoryType');
      if (memoryType && !['user', 'feedback', 'project', 'reference', 'preference'].includes(memoryType))
        return fail('Choose a supported memory type.');
      const limit = clamp(num(args, 'limit') || 50, 1, 100);
      const offset = Math.max(0, Math.min(10000, num(args, 'offset')));
      const where = ['account_id = ?'], bind = [me.id];
      if (projectId) { where.push('project_id = ?'); bind.push(projectId); }
      if (memoryType) { where.push('memory_type = ?'); bind.push(memoryType); }
      bind.push(limit, offset);
      const rows = Array.from(this.sql.exec('SELECT id, project_id, memory_type, content, tags, importance, source_session_id, created_at, updated_at FROM ai_memories WHERE ' +
        where.join(' AND ') + ' ORDER BY importance DESC, updated_at DESC LIMIT ? OFFSET ?', ...bind));
      return okay({ memories: rows.map((r) => {
        let tags = []; try { tags = JSON.parse(r.tags); } catch { /* keep corrupt legacy tags empty */ }
        return { id: r.id, projectId: r.project_id, memoryType: r.memory_type, content: r.content, tags,
          importance: Number(r.importance), sourceSessionId: r.source_session_id,
          createdAt: Number(r.created_at), updatedAt: Number(r.updated_at) };
      }) });
    }
    if (name === 'ai.memory.update') {
      const id = str(args, 'memoryId');
      const rows = id ? Array.from(this.sql.exec('SELECT id, content, tags, importance FROM ai_memories WHERE id = ? AND account_id = ?', id, me.id)) : [];
      if (!rows.length) return fail('That memory was not found.');
      const previous = rows[0];
      const content = args.content === undefined ? previous.content : cleanText(str(args, 'content'), 4300, true);
      if (!content) return fail('Memory content is required.');
      let tags = []; try { tags = JSON.parse(previous.tags); } catch { tags = []; }
      if (Array.isArray(args.tags)) tags = [...new Set(args.tags.filter((x) => typeof x === 'string')
        .map((x) => cleanText(x, 32)).filter(Boolean))].slice(0, 10);
      const importance = args.importance === undefined ? Number(previous.importance)
        : clamp(Number.isFinite(args.importance) ? Math.round(args.importance) : 3, 1, 5);
      const t = now();
      this.sql.exec('UPDATE ai_memories SET content = ?, tags = ?, importance = ?, updated_at = ? WHERE id = ? AND account_id = ?',
        content, JSON.stringify(tags), importance, t, id, me.id);
      this.aiMemoryAudit(me, 'memory.updated', 'memory', id);
      return okay({ memory: { id, content, tags, importance, updatedAt: t } });
    }
    if (name === 'ai.memory.delete') {
      const id = str(args, 'memoryId');
      const rows = id ? Array.from(this.sql.exec('SELECT id FROM ai_memories WHERE id = ? AND account_id = ?', id, me.id)) : [];
      if (!rows.length) return fail('That memory was not found.');
      this.sql.exec('DELETE FROM ai_memories WHERE id = ? AND account_id = ?', id, me.id);
      this.aiMemoryAudit(me, 'memory.deleted', 'memory', id);
      return okay({ deleted: true });
    }

    if (name === 'ai.preferences.get') return okay({ preferences: this.aiPreferencesFor(me.id) });

    if (name === 'ai.preferences.update') {
      const hasTraining = typeof args.trainingEnabled === 'boolean';
      const hasReference = typeof args.referenceEnabled === 'boolean';
      if (!hasTraining && !hasReference) return fail('Choose at least one AI data preference to update.');
      const previous = this.aiPreferencesFor(me.id);
      const trainingEnabled = hasTraining ? args.trainingEnabled : previous.trainingEnabled;
      const referenceEnabled = hasReference ? args.referenceEnabled : previous.referenceEnabled;
      // Only reference (opt-in) needs the notice confirmed. Training is on by default; turning it
      // back on after turning it off needs no extra step.
      const enabling = referenceEnabled && !previous.referenceEnabled;
      const noticeChanged = referenceEnabled &&
        (previous.policyVersion !== FYXA_AI_POLICY_VERSION || previous.noticeVersion !== FYXA_AI_NOTICE_VERSION);
      const requiresNotice = enabling || noticeChanged;
      if (requiresNotice && (args.confirm !== true || args.noticeVersion !== FYXA_AI_NOTICE_VERSION))
        return fail('Review the current Fyxa AI data notice and confirm before enabling these uses.');
      const t = now();
      const noticeVersion = requiresNotice ? FYXA_AI_NOTICE_VERSION : previous.noticeVersion;
      // (about training: on because the person left it on / chose it, or off because they opted out)
      const consentMethod = trainingEnabled ? (previous.trainingEnabled && previous.trainingDefault ? 'default_opt_out' : 'chose_on') : 'opt_out';
      this.sql.exec(`INSERT OR REPLACE INTO ai_training_preferences
        (account_id, training_enabled, reference_enabled, policy_version, notice_version, consent_method, updated_at, effective_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?)`,
        me.id, trainingEnabled ? 1 : 0, referenceEnabled ? 1 : 0, FYXA_AI_POLICY_VERSION,
        noticeVersion || '', consentMethod, t, t);
      this.aiAudit(me, 'preferences.updated', null, { trainingEnabled, referenceEnabled,
        policyVersion: FYXA_AI_POLICY_VERSION, noticeVersion: noticeVersion || '', consentMethod });
      if (!trainingEnabled) {
        // Opt-out removes pending learning signals immediately. No later dataset builder
        // can accidentally include a previously captured event from this account.
        this.sql.exec('DELETE FROM ai_learning_signals WHERE account_id = ?', me.id);
        this.sql.exec('DELETE FROM ai_dataset_screenings WHERE owner_id = ?', me.id);
      }
      this.aiRecomputeAccountEligibility(me.id);
      return okay({ preferences: this.aiPreferencesFor(me.id) });
    }

    if (name === 'ai.content.eligibility.get') {
      const contentId = str(args, 'contentId');
      const asset = contentId && this.assets.get(contentId);
      if (!asset || asset.creator !== me.id) return fail('That upload was not found.');
      const row = this.aiContentRow(contentId);
      return okay({ eligibility: this.aiContentResult(asset, row) });
    }

    if (name === 'ai.content.eligibility.update') {
      const contentId = str(args, 'contentId');
      const asset = contentId && this.assets.get(contentId);
      if (!asset || asset.creator !== me.id) return fail('That upload was not found.');
      const storedPrevious = this.aiContentRow(contentId);
      const previous = storedPrevious && storedPrevious.owner_id === me.id ? storedPrevious : null;
      const choiceValue = (value, fallback) => value === undefined ? fallback
        : value === 'inherit' ? 0 : value === 'include' ? 1 : value === 'exclude' ? -1 : null;
      const trainingChoice = choiceValue(args.trainingChoice, previous ? Number(previous.training_choice) : 0);
      const referenceChoice = choiceValue(args.referenceChoice, previous ? Number(previous.reference_choice) : 0);
      if (trainingChoice === null || referenceChoice === null)
        return fail('Each content preference must be include, exclude, or inherit.');
      if (args.rightsAttested !== undefined && typeof args.rightsAttested !== 'boolean')
        return fail('The rights confirmation must be true or false.');
      const needsAttestation = trainingChoice === 1 || referenceChoice === 1;
      const rightsAttested = args.rightsAttested === true ? 1
        : args.rightsAttested === false ? 0 : Number(previous && previous.rights_attested || 0);
      if (needsAttestation && !rightsAttested)
        return fail('Confirm that you have the rights needed for the selected AI uses.');
      let rightsStatus = previous ? previous.rights_status : 'unverified';
      if (args.rightsAttested === true && rightsStatus !== 'approved') rightsStatus = 'pending_review';
      if (args.rightsAttested === false) rightsStatus = 'unverified';
      const t = now();
      this.sql.exec(`INSERT OR REPLACE INTO ai_content_eligibility
        (content_id, owner_id, content_type, training_choice, reference_choice, rights_attested, rights_status,
         privacy_status, training_eligible, reference_eligible, training_exclusion_reason, reference_exclusion_reason,
         policy_version, updated_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, 0, 0, 'pending_recalculation', 'pending_recalculation', ?, ?)`,
        contentId, me.id, String(asset.kind || 'unknown'), trainingChoice, referenceChoice, rightsAttested, rightsStatus,
        (asset.access || 'public') === 'public' ? 'public' : 'private', FYXA_AI_POLICY_VERSION, t);
      this.aiTrackedContent.add(contentId);
      this.aiEligibilityFingerprint.set(contentId, this.aiAssetFingerprint(asset));
      const state = this.aiRecomputeContentEligibility(contentId);
      this.aiAudit(me, 'content.preference.updated', contentId, { trainingChoice, referenceChoice, rightsAttested: !!rightsAttested });
      return okay({ eligibility: state });
    }

    if (name === 'ai.content.reviewQueue') {
      if (!this.isStaff(me)) return fail('Only staff can review AI content rights.');
      const limit = clamp(num(args, 'limit') || 50, 1, 100);
      const offset = Math.max(0, Math.trunc(num(args, 'offset')) || 0);
      const totalRow = [...this.sql.exec("SELECT COUNT(*) AS count FROM ai_content_eligibility WHERE rights_status = 'pending_review'")][0];
      const total = Number(totalRow && totalRow.count || 0);
      const items = [];
      for (const row of this.sql.exec(`SELECT content_id, owner_id, content_type, privacy_status, rights_attested, updated_at
        FROM ai_content_eligibility WHERE rights_status = 'pending_review' ORDER BY updated_at ASC LIMIT ? OFFSET ?`, limit, offset)) {
        const asset = this.assets.get(row.content_id);
        if (!asset || asset.creator !== row.owner_id) continue;
        const owner = this.users.get(row.owner_id);
        items.push({ contentId: row.content_id, contentType: row.content_type, title: String(asset.name || ''),
          ownerId: row.owner_id, owner: owner ? this.publicUser(owner) : null, privacyStatus: row.privacy_status,
          rightsAttested: !!row.rights_attested, updatedAt: Number(row.updated_at || 0) });
      }
      return okay({ items, limit, offset, total });
    }

    if (name === 'ai.content.review') {
      if (!this.isStaff(me)) return fail('Only staff can review AI content rights.');
      const contentId = str(args, 'contentId');
      const row = contentId && this.aiContentRow(contentId);
      const asset = contentId && this.assets.get(contentId);
      if (!row || !asset || row.owner_id !== asset.creator) return fail('That upload was not found.');
      const rightsStatus = str(args, 'rightsStatus');
      if (!['approved', 'rejected', 'unverified'].includes(rightsStatus))
        return fail('Choose approved, rejected, or unverified.');
      if (rightsStatus === 'approved' && !row.rights_attested)
        return fail('The creator must first confirm they have the necessary rights.');
      const reason = cleanText(str(args, 'reason'), 160);
      if (rightsStatus === 'approved' && reason.length < 8)
        return fail('Add a review note explaining the rights evidence before approving this content.');
      this.sql.exec('UPDATE ai_content_eligibility SET rights_status = ?, updated_at = ? WHERE content_id = ?',
        rightsStatus, now(), contentId);
      const state = this.aiRecomputeContentEligibility(contentId);
      this.sql.exec('INSERT INTO ai_training_audit (id, account_id, content_id, event_type, details, created_at) VALUES (?, ?, ?, ?, ?, ?)',
        randomHex(16), row.owner_id, contentId, 'content.rights.reviewed', JSON.stringify({ actorId: me.id, rightsStatus, reason }), now());
      return okay({ eligibility: state });
    }

    if (name === 'ai.moderation.queue') {
      if (!this.isStaff(me)) return fail('Only staff can view Fyxa moderation cases.');
      const limit = clamp(num(args, 'limit') || 100, 1, 100);
      const offset = Math.max(0, Math.trunc(num(args, 'offset')) || 0);
      return okay(this.aiModerationQueue(limit, offset));
    }
    if (name === 'ai.moderation.review') {
      if (!this.isStaff(me)) return fail('Only staff can review Fyxa moderation cases.');
      const caseId = str(args, 'caseId'), outcome = str(args, 'outcome');
      if (!['action_taken', 'dismissed', 'escalated'].includes(outcome)) return fail('Choose action_taken, dismissed, or escalated.');
      const note = cleanText(str(args, 'note'), 500, true);
      if (note.length < 3) return fail('Add a short staff note explaining the decision.');
      const existing = [...this.sql.exec('SELECT id, author_id, source_type FROM ai_moderation_cases WHERE id = ? AND status = ?', caseId, 'open')][0];
      if (!existing) return fail('That moderation case is no longer open.');
      this.sql.exec(`UPDATE ai_moderation_cases SET status = 'closed', reviewed_by = ?, reviewed_at = ?, outcome = ?, staff_note = ? WHERE id = ? AND status = 'open'`,
        me.id, now(), outcome, note, caseId);
      this.staffDid(me, 'fyxa_moderation', 'Reviewed Fyxa moderation case (' + outcome + ') for ' + existing.source_type, existing.author_id);
      return okay(this.aiModerationQueue(100));
    }
    if (name === 'ai.learning.capture') {
      const prefs = this.aiPreferencesFor(me.id);
      if (!prefs.trainingEnabled) return okay({ recorded: false, reason: 'opted_out' });
      const provider = str(args, 'provider');
      if (!['ollama', 'claude', 'cloud'].includes(provider)) return fail('Choose a supported Fyxa provider.');
      const model = cleanText(str(args, 'model'), 96);
      const categories = ['scripting', 'physics', 'networking', 'ui', 'asset_creation', 'debugging', 'gameplay', 'general'];
      const category = categories.includes(str(args, 'category')) ? str(args, 'category') : 'general';
      const rawTools = Array.isArray(args.tools) ? args.tools.slice(0, 20) : [];
      const tools = [];
      let failures = 0;
      for (const item of rawTools) {
        if (!item || typeof item !== 'object') continue;
        const name = cleanText(str(item, 'name'), 96);
        const outcome = str(item, 'outcome');
        if (!name || !/^[A-Za-z0-9_.:-]+$/.test(name) || !['success', 'failure', 'unknown'].includes(outcome)) continue;
        tools.push({ name, outcome });
        if (outcome === 'failure') failures++;
      }
      const todayCount = [...this.sql.exec('SELECT COUNT(*) AS count FROM ai_learning_signals WHERE account_id = ? AND created_at >= ?', me.id, now() - 86400)][0];
      if (Number(todayCount?.count || 0) >= 50) return okay({ recorded: false, reason: 'daily_limit' });
      const t = now(), id = randomHex(16);
      this.sql.exec('DELETE FROM ai_learning_signals WHERE created_at < ?', t - 90 * 86400);
      const label = failures ? 'tool_failure' : 'awaiting_feedback';
      this.sql.exec(`INSERT INTO ai_learning_signals
        (id, account_id, provider, model, category, tool_summary, tool_failures, quality_label, created_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`,
        id, me.id, provider, model || 'unknown', category, JSON.stringify(tools), failures, label, t);
      return okay({ recorded: true, signalId: id, qualityLabel: label, toolFailures: failures });
    }
    if (name === 'ai.learning.feedback') {
      const id = str(args, 'signalId');
      const rating = args.rating;
      const reason = str(args, 'reason');
      if (!id || !/^[a-f0-9]{32}$/.test(id)) return fail('That Fyxa feedback record was not found.');
      if (rating !== 1 && rating !== -1) return fail('Choose helpful or not helpful.');
      const allowedReasons = rating === 1 ? ['helpful'] : ['incorrect', 'incomplete', 'irrelevant', 'tool_failure', 'unsafe', 'other'];
      if (!allowedReasons.includes(reason)) return fail('Choose a supported feedback reason.');
      const row = [...this.sql.exec('SELECT id FROM ai_learning_signals WHERE id = ? AND account_id = ?', id, me.id)][0];
      if (!row) return fail('That Fyxa feedback record was not found.');
      const label = rating > 0 ? 'user_helpful' : 'user_not_helpful';
      this.sql.exec('UPDATE ai_learning_signals SET feedback_rating = ?, feedback_reason = ?, feedback_at = ?, quality_label = ? WHERE id = ? AND account_id = ?',
        rating, reason, now(), label, id, me.id);
      return okay({ saved: true, qualityLabel: label, reason });
    }
    if (name === 'ai.learning.history') {
      const events = Array.from(this.sql.exec(`SELECT id, provider, model, category, tool_summary, tool_failures,
        quality_label, feedback_rating, feedback_reason, created_at, feedback_at
        FROM ai_learning_signals WHERE account_id = ? ORDER BY created_at DESC LIMIT 50`, me.id));
      return okay({ events: events.map((r) => {
        let tools = [];
        try { tools = JSON.parse(r.tool_summary); } catch { /* malformed legacy summary remains empty */ }
        return { id: r.id, provider: r.provider, model: r.model, category: r.category, tools,
          toolFailures: Number(r.tool_failures), qualityLabel: r.quality_label,
          feedbackRating: r.feedback_rating === null ? null : Number(r.feedback_rating),
          feedbackReason: r.feedback_reason, createdAt: Number(r.created_at),
          feedbackAt: r.feedback_at === null ? null : Number(r.feedback_at) };
      }) });
    }
    if (name === 'ai.learning.delete') {
      this.sql.exec('DELETE FROM ai_learning_signals WHERE account_id = ?', me.id);
      this.aiAudit(me, 'learning.signals.deleted', null, { purpose: 'training' });
      return okay({ deleted: true });
    }

    if (name === 'ai.learning.admin.summary') {
      if (!this.isStaff(me)) return fail('Only staff can view Fyxa learning quality summaries.');
      const rows = Array.from(this.sql.exec(`SELECT category, quality_label, COUNT(*) AS count
        FROM ai_learning_signals WHERE created_at >= ? GROUP BY category, quality_label ORDER BY category, quality_label`, now() - 30 * 86400));
      return okay({ days: 30, counts: rows.map((r) => ({ category: r.category, qualityLabel: r.quality_label, count: Number(r.count) })) });
    }

    if (name === 'ai.datasets.admin.screen') {
      if (!this.isStaff(me)) return fail('Only staff can screen Fyxa dataset candidates.');
      const limit = clamp(num(args, 'limit') || 5, 1, 5);
      const offset = Math.max(0, Math.trunc(num(args, 'offset')) || 0);
      const eligible = [];
      for (const asset of this.assets.values()) {
        if (asset.kind !== 'game') continue;
        const row = this.aiContentRow(asset.id);
        const state = this.aiContentResult(asset, row);
        if (state.trainingEligible) eligible.push(asset);
      }
      eligible.sort((a, b) => Number(b.updated || b.created || 0) - Number(a.updated || a.created || 0));
      const items = [];
      for (const asset of eligible.slice(offset, offset + limit)) {
        const file = this.readFile(asset.id);
        const latestVersion = asset.versions && asset.versions.length ? asset.versions[asset.versions.length - 1].v : 1;
        const sourceRevision = String(asset.updated || asset.created || 0) + ':' + String(asset.size || (file && file.length) || 0) + ':' + String(latestVersion);
        let cached = [...this.sql.exec('SELECT source_revision, result_json, scanned_at FROM ai_dataset_screenings WHERE content_id = ?', asset.id)][0];
        let scan;
        if (cached && cached.source_revision === sourceRevision) {
          try { scan = JSON.parse(cached.result_json); } catch { scan = null; }
        }
        if (!scan) {
          scan = screenFyxaTrainingSource(file);
          this.sql.exec('INSERT OR REPLACE INTO ai_dataset_screenings (content_id, owner_id, source_revision, result_json, scanned_at) VALUES (?, ?, ?, ?, ?)',
            asset.id, asset.creator, sourceRevision, JSON.stringify(scan), now());
          cached = { scanned_at: now() };
        }
        items.push({ contentId: asset.id, title: String(asset.name || '').slice(0, 100), sourceRevision,
          scannedAt: Number(cached && cached.scanned_at || now()), screening: scan });
      }
      const summary = {};
      for (const item of items) summary[item.screening.status] = (summary[item.screening.status] || 0) + 1;
      return okay({ items, summary, eligibleGames: eligible.length, limit, offset,
        datasetExportEnabled: false, note: 'Screening is advisory only. No source text is exported and no item is training-ready; age and human-review gates are not implemented.' });
    }

    if (name === 'ai.datasets.admin.screenings') {
      if (!this.isStaff(me)) return fail('Only staff can view Fyxa dataset screening results.');
      const limit = clamp(num(args, 'limit') || 50, 1, 100);
      const rows = Array.from(this.sql.exec('SELECT s.content_id, s.owner_id, s.source_revision, s.result_json, s.scanned_at, a.data FROM ai_dataset_screenings s LEFT JOIN assets a ON a.id = s.content_id ORDER BY s.scanned_at DESC LIMIT ?', limit));
      const items = [];
      for (const row of rows) {
        let asset = null, screening = null;
        try { asset = row.data ? JSON.parse(row.data) : null; } catch { asset = null; }
        try { screening = JSON.parse(row.result_json); } catch { screening = null; }
        if (!asset || !screening || asset.creator !== row.owner_id) continue;
        const current = this.aiContentResult(asset, this.aiContentRow(row.content_id));
        const latestVersion = asset.versions && asset.versions.length ? asset.versions[asset.versions.length - 1].v : 1;
        const revision = String(asset.updated || asset.created || 0) + ':' + String(asset.size || 0) + ':' + String(latestVersion);
        if (!current.trainingEligible || revision !== row.source_revision) continue;
        items.push({ contentId: row.content_id, title: String(asset.name || '').slice(0, 100),
          sourceRevision: row.source_revision, scannedAt: Number(row.scanned_at), screening });
      }
      return okay({ items, count: items.length, datasetExportEnabled: false });
    }

    if (name === 'ai.training.history') {
      const events = [];
      for (const r of this.sql.exec('SELECT event_type, content_id, details, created_at FROM ai_training_audit WHERE account_id = ? ORDER BY created_at DESC LIMIT 50', me.id)) {
        let details = {};
        try { details = JSON.parse(r.details); } catch { /* old/corrupt audit rows stay opaque */ }
        events.push({ event: r.event_type, contentId: r.content_id || null, details, createdAt: Number(r.created_at) });
      }
      return okay({ events });
    }
    return fail('The server doesn\'t know how to do "' + name + '". It might need updating.');
  }

  // --- the requests (GbServer::op) ---
  op(name, me, args) {
    const t = now(), today = utcDay(t);
    if (me && me.userId > 0) this.subsTick(me);   // creator-subs.js: renew supporter months that ran out
    // Staff numbers: right now from here, and the last 60 days from Supabase (supabaseFollowUp).
    if (name === 'admin.numbers') {
      if (!this.isStaff(me)) return fail('Only staff can see this.');
      const live = this.liveNumbers();
      const kinds = { games: 0, items: 0 };
      for (const a of this.assets.values()) { if (a.kind === 'game') kinds.games++; else if (isCatalogItem(a.kind)) kinds.items++; }
      const out = { now: Object.assign(live, kinds), days: [], topGames: [] };
      if (this.env.SUPABASE_URL && this.env.SUPABASE_SECRET_KEY) out.supabase = { numbers: true };
      return okay(out);
    }
    // Just "is this account staff?" (the home server page, worker/index.js, signs in with this).
    if (name === 'staff.check') {
      if (!this.isStaff(me)) return fail('Only staff can do this.');
      return okay({ staff: true, official: this.isOfficial(me) });
    }
    if (name === 'staff.database.stats') {
      if (!this.isStaff(me)) return fail('Only staff can view database diagnostics.');
      return okay({ database: this.databaseDiagnostics() });
    }


    if (name === 'hello') {
      let n = cleanText(str(args, 'name'), 20);
      if (me.userId > 0) n = me.username;
      if (n) {
        if ((nameIsReserved(n) && !this.isOfficial(me)) || filterText(n) !== n) n = 'Player';
        me.name = n;
      }
      if (Array.isArray(args.grants))
        for (const g of args.grants)
          if (Array.isArray(g) && g.length === 2 && typeof g[0] === 'string' && typeof g[1] === 'string' &&
              grantValid(this.official, g[0], me.id, g[1])) me.grants[g[0]] = g[1];
      this.saveUser(me);
      return okay({ me: this.meJson(me), server: { name: this.name, protocol: 1, official: this.official } });
    }
    if (name === 'profile') {
      const want = str(args, 'id');
      const u = want && want.length < 12 && /^[0-9]+$/.test(want) ? this.findUserId(Number(want)) : this.findPerson(want);
      if (!u || u.userId === 0) return fail('There\'s no account with that ID on this server.');
      // Redact permanent terminations from public profiles. Timed bans remain visible.
      // Everyone but staff sees "[ Content Deleted ]"; staff still see the profile, marked deleted.
      const deleted = (u.banned && !u.bannedUntil) || u.name === kDeletedName;
      if (deleted && !this.isStaff(me)) {
        return Object.assign(fail('USER_DELETED: [ Content Deleted ] — This user has been deleted.'), { code: 'USER_DELETED' });
      }
      const user = Object.assign(this.publicUser(u), { badges: this.badgesOf(u), avatar: u.avatar || null }, deleted ? { deleted: true } : {});
      const creations = [...this.assets.values()].filter((a) => a.creator === u.id && this.canPlay(a, me)).map((a) => this.publicAsset(a));
      const groups = this.groupsOf(u.id).map((g) => Object.assign(this.publicGroup(g), { role: this.rankIn(g, u.id).name }));
      const friendship = u.id === me.id ? 'self' : me.friends.includes(u.id) ? 'friends'
        : me.friendOut.includes(u.id) ? 'sent' : me.friendIn.includes(u.id) ? 'received' : 'none';
      // Like a Roblox profile: what they're wearing, some friends, visits to their games.
      const wearing = this.wornItems(u);
      const friends = u.friends.slice(0, 9).map((id) => this.users.get(id)).filter(Boolean)
        .map((f) => Object.assign(this.publicUser(f), { avatar: f.avatar || null, online: this.presence(me, f).online, wearing: this.wornItems(f) }));
      const placeVisits = creations.filter((a) => a.kind === 'game').reduce((n, a) => n + (a.plays || 0), 0);
      // Game badges (made by game creators, earned by playing) - separate from the
      // Guts&Bolts badges above, which only staff give out.
      const gameBadges = (u.gameBadges || []).map(([bid, gid, when]) => {
        const g = this.assets.get(gid), b = g && (g.badges || []).find((x) => x.id === bid);
        return b ? { id: b.id, name: b.name, description: b.description, color: b.color, game: gid, gameName: g.name, earned: when } : null;
      }).filter(Boolean).reverse();
      // Their inventory (the first few; profile.inventory has the rest), unless they hid it.
      const canSee = this.seesInventory(me, u), owns = canSee ? this.inventoryOf(u, 'all', me) : [];
      const inventory = { hidden: !canSee, total: owns.length, items: owns.slice(0, 12) };
      return okay({ user, creations, groups, friendCount: u.friends.length, friendship, wearing, friends, inventory,
        background: this.backgroundOf(u),   // backgrounds.js
        followerCount: (u.followers || []).length, followingCount: (u.following || []).length,
        indexable: this.privacyOf(u).search === 'everyone',   // they let search engines show this profile (seo.js)
        isFollowing: (me.following || []).includes(u.id), blocked: (me.blocked || []).includes(u.id),
        online: this.presence(me, u).online, playing: this.presence(me, u).playing, placeVisits, gameBadges,
        playtime: playtimeJson(u),   // close-friends.js
        blurb: u.blurb || '', status: (u.posts || [])[0] || null, playerBadges: this.playerBadgesOf(u), allPlayerBadges: PLAYER_BADGES,
        achievements: achievementsOf(achievementStats(u, [...this.assets.values()].filter((a) => a.creator === u.id), t, this.uploadCounts(u.id))) });   // (uploadCounts: leaderboards.js)
    }
    if (name === 'profile.inventory') {
      // Everything someone owns (catalog items, games, audio, models...), a page at a time, in one group (INVENTORY_CATS).
      const want = str(args, 'id');
      const u = want && want.length < 12 && /^[0-9]+$/.test(want) ? this.findUserId(Number(want)) : this.findPerson(want);
      if (!u || u.userId === 0) return fail('There\'s no account with that ID on this server.');
      if (!this.seesInventory(me, u)) return okay({ user: this.publicUser(u), hidden: true, cat: 'all', total: 0, counts: {}, items: [] });
      const cat = INVENTORY_CATS.includes(str(args, 'cat')) ? str(args, 'cat') : 'all';
      const all = this.inventoryOf(u, 'all', me);
      const counts = Object.fromEntries(INVENTORY_CATS.map((c) => [c, all.filter((a) => inventoryCat(c, a)).length]));
      const list = cat === 'all' ? all : all.filter((a) => inventoryCat(cat, a));
      const offset = Math.max(0, num(args, 'offset'));
      const limit = 'limit' in args ? clamp(num(args, 'limit'), 1, 100) : 60;
      return okay({ user: this.publicUser(u), hidden: false, cat, total: list.length, counts, items: list.slice(offset, offset + limit) });
    }
    if (name === 'people.list') {
      // Someone's friends, who they follow, or their followers (anyone can look, like a
      // Roblox profile). A page at a time: Guts follows everybody. (Server.cpp has the same.)
      const u = this.findPerson(str(args, 'user'));
      if (!u || u.userId === 0) return fail('There\'s no account with that ID on this server.');
      const which = ['friends', 'following', 'followers'].includes(str(args, 'which')) ? str(args, 'which') : 'friends';
      const ids = (u[which] || []).filter((id) => this.users.has(id));
      const all = ids.map((id) => this.users.get(id)).filter((p) => p.userId > 0).sort((a, b) => a.userId - b.userId);
      const offset = Math.max(0, num(args, 'offset'));
      const limit = 'limit' in args ? clamp(num(args, 'limit'), 1, 100) : 60;
      const people = all.slice(offset, offset + limit).map((p) => Object.assign(this.publicUser(p),
        { avatar: p.avatar || null, online: this.presence(me, p).online }));
      return okay({ user: this.publicUser(u), which, total: all.length, people });
    }
    if (name === 'users.search') {
      let q = lower(cleanText(str(args, 'query'), 64));
      if (q[0] === '#') q = q.slice(1);
      if (q[0] === '@') q = q.slice(1);
      const wantId = q && q.length < 12 && /^[0-9]+$/.test(q) ? Number(q) : -1;
      const found = [...this.users.values()].filter((u) => !u.banned && u.userId > 0 &&
        (!q || u.userId === wantId || lower(u.name).includes(q) || lower(u.username).includes(q)) &&
        this.peopleShown(str(args, 'show'), u, me));   // the People page's tabs (group-pages.js)
      found.sort((a, b) => {
        const ea = lower(a.username) === q || a.userId === wantId, eb = lower(b.username) === q || b.userId === wantId;
        if (ea !== eb) return ea ? -1 : 1;
        const va = this.isVerified(a), vb = this.isVerified(b);
        if (va !== vb) return va ? -1 : 1;
        return b.lastSeen - a.lastSeen;
      });
      return okay({ users: found.slice(0, 50).map((u) => this.personCard(u, me)) });   // (with avatars and levels: group-pages.js)
    }
    if (name.startsWith('fyxacloud.') || name === 'admin.fyxaCloud') return this.fyxaCloudOp(name, me, args);   // fyxa-cloud.js
    if (name.startsWith('ai.')) return this.aiOp(name, me, args);
    if (name.startsWith('account.')) return this.accountOp(name, me, args);
    if (name.startsWith('groups.')) return this.groupOp(name, me, args);
    if (name.startsWith('forum.')) return this.forumOp(name, me, args);
    if (name.startsWith('friends.') || name.startsWith('follow.')) return this.friendOp(name, me, args);
    if (name.startsWith('banlist.') || name === 'game.banLists' || name === 'game.ban' || name === 'game.letIn') return this.banListOp(name, me, args);   // banlists.js
    if (name === 'profile.background') return this.backgroundOp(name, me, args);   // backgrounds.js
    if (name.startsWith('experiments.') || name === 'analytics.log') return this.experimentsOp(name, me, args);   // experiments.js
    if (name.startsWith('journeys.')) return this.journeysOp(name, me, args);   // journeys.js
    if (name === 'game.promo') return this.promoTextOp(name, me, args);   // promotext.js
    if (name.startsWith('share.')) return this.shareOp(name, me, args);   // sharelinks.js
    if (name.startsWith('launchpad.')) return this.launchpadOp(name, me, args);   // launchpad.js
    if (name === 'game.rating' || name === 'game.rate' || name === 'rating.limit') return this.ratingOp(name, me, args);   // ratings.js
    if (name === 'asset.license' || name === 'asset.licenses') return this.licenseOp(name, me, args);   // licenses.js
    if (name === 'notes.prefs' || name === 'notes.mute') return this.notifyPrefsOp(name, me, args);   // notify-prefs.js
    if (['game.testers', 'game.addTester', 'game.removeTester', 'game.testerNote', 'game.amTester'].includes(name)) return this.testerOp(name, me, args);   // testers.js
    if (name.startsWith('art.')) return this.artOp(name, me, args);   // art.js
    if (name.startsWith('audio.')) return this.audioOp(name, me, args);   // audio.js
    if (name.startsWith('paste.')) return this.pasteOp(name, me, args);   // paste.js
    if (name.startsWith('feedback.')) return this.feedbackOp(name, me, args);   // game-feedback.js
    if (name.startsWith('sub.')) return this.subOp(name, me, args);   // creator-subs.js
    if (name.startsWith('job.')) return this.jobOp(name, me, args);   // jobs.js
    if (name.startsWith('calendar.')) return this.calendarOp(name, me, args);   // calendar.js
    if (name.startsWith('jam.')) return this.jamOp(name, me, args);   // jams.js
    if (name.startsWith('missions.')) return this.missionsOp(name, me, args);   // missions.js
    if (name.startsWith('tourney.')) return this.tourneyOp(name, me, args);   // tournaments.js
    if (name.startsWith('watch.')) return this.watchOp(name, me, args);   // watch-parties.js
    if (name.startsWith('space.')) return this.spaceOp(name, me, args);   // personal-spaces.js
    if (name.startsWith('con.')) return this.conOp(name, me, args);   // convention.js
    if (name.startsWith('discover.') || name.startsWith('gamelist.')) return this.discoverOp(name, me, args);   // discover.js
    if (name === 'search.all') return this.siteSearchOp(name, me, args);   // sitesearch.js
    if (name.startsWith('press.')) return this.pressOp(name, me, args);   // press.js
    if (name.startsWith('image.')) return this.imageOp(name, me, args);   // image.js
    if (name.startsWith('board.')) return this.boardOp(name, me, args);   // boards.js
    if (name.startsWith('wall.') || name === 'levels.me' || name === 'showcase.set') return this.levelsOp(name, me, args);   // levels.js
    if (name === 'line.get' || name === 'line.collect') return this.lineOp(name, me, args);   // assembly-line.js
    if (name.startsWith('leaders.')) return this.leadersOp(name, me, args);   // leaderboards.js
    if (name.startsWith('video.')) return this.videoOp(name, me, args);   // videos.js
    if (name.startsWith('stream.')) return this.streamOp(name, me, args);   // streams.js
    if (name.startsWith('academy.')) return this.academyOp(name, me, args);   // academy.js
    if (name.startsWith('servers.')) return this.serverOp(name, me, args);
    if (name.startsWith('data.')) return this.dataOp(name, me, args);
    if (name.startsWith('msg.')) return this.msgOp(name, me, args);
    if (name.startsWith('mem.')) return this.memOp(name, me, args);
    if (name === 'http.request') return this.webOp(name, me, args);
    if (name.startsWith('call.') || name.startsWith('team.') || name === 'chat.inbox' || name === 'chat.bridge' || name === 'chat.unbridge' || name === 'presence.set') return this.chatOp(name, me, args);   // HttpService (game-web.js)
    if (name === 'game.secrets' || name === 'game.secretSet' || name === 'game.secretRemove') return this.secretOp(name, me, args);
    if (name.startsWith('learn.')) return this.learnOp(name, me, args);
    if (name.startsWith('roadmap.')) return this.roadmapOp(name, me, args);
    if (name.startsWith('gamelog.')) return this.gameLogOp(name, me, args);
    if (name.startsWith('events.')) return this.eventsOp(name, me, args);
    if (name.startsWith('updates.')) return this.updateOp(name, me, args);
    if (name.startsWith('block.') || name.startsWith('report.')) return this.safetyOp(name, me, args);
    if (name.startsWith('appeal.')) return this.appealOp(name, me, args);
    if (name.startsWith('support.')) return this.supportOp(name, me, args);
    if (name.startsWith('connect.')) return this.connectOp(name, me, args);
    // "I'm still here" (for friends' online dots); the answer keeps your account fresh
    // (a new warning, or Bolts someone sent you, shows up within a minute).
    if (name === 'ping') return okay({ me: this.meJson(me) });

    // chat.translate { text, from, to }: one chat line in `to`'s language. The answer comes after
    // the request (fetch() calls translate()), since the translator takes a moment.
    if (name === 'chat.translate') {
      const text = cleanText(str(args, 'text'), 200), from = lower(str(args, 'from')), to = lower(str(args, 'to'));
      if (!text) return fail('Nothing to translate.');
      if (!TRANSLATE_LANGS.has(from) || !TRANSLATE_LANGS.has(to)) return fail('Chat can\'t be translated between those languages yet.');
      if (from === to) return okay({ text: filterText(text), from, to });
      const done = this.translations && this.translations.get(from + '|' + to + '|' + text);
      if (done !== undefined) return okay({ text: done, from, to });
      if (!this.env.AI) return fail('Chat translation isn\'t turned on for this server.');
      return okay({ translate: { text, from, to } });
    }

    if (name === 'avatar.set') {
      // Your look, shared by the website and the apps. Colours are 0-255 whole numbers.
      const a = args.avatar && typeof args.avatar === 'object' ? args.avatar : null;
      if (!a) return fail('That avatar looks wrong.');
      const rgb = (v, allowNone) => {
        if (!Array.isArray(v) || v.length !== 3 || !v.every((x) => Number.isInteger(x))) return null;
        if (allowNone && v.every((x) => x < 0)) return [-1, -1, -1];
        return v.map((x) => clamp(x, 0, 255));
      };
      const colors = {};
      for (const part of ['head', 'torso', 'leftArm', 'rightArm', 'leftLeg', 'rightLeg']) {
        colors[part] = rgb(a[part]);
        if (!colors[part]) return fail('That avatar looks wrong.');
      }
      const hat = Number.isInteger(a.hat) ? clamp(a.hat, 0, 4) : 0;
      const hatColor = rgb(a.hatColor, true) || [-1, -1, -1];
      const wearing = Array.isArray(a.wearing) ? a.wearing.filter((w) => typeof w === 'string' && this.canWear(me, w)).slice(0, 12) : [];
      me.avatar = Object.assign(colors, { hat, hatColor, wearing, updated: t }, bodyChoices(a, me.avatar));   // (bodyscale.js: sizes, B6 or B15)
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'emotes.equip') {
      // Put an emote you own in one of your emote menu's slots (1-8), or empty the slot (id '').
      // An emote already in another slot moves to this one.
      const slot = num(args, 'slot');
      if (!Number.isInteger(slot) || slot < 1 || slot > kEmoteSlots) return fail('Pick a slot from 1 to ' + kEmoteSlots + '.');
      const slots = this.emoteSlots(me);
      const a = str(args, 'id') ? this.assets.get(str(args, 'id')) : null;
      if (str(args, 'id')) {
        if (!a || a.kind !== 'emote') return fail('That emote doesn\'t exist (any more).');
        if (!me.owned.includes(a.id)) return fail('Get it from the catalog first.');
        for (let i = 0; i < kEmoteSlots; i++) if (slots[i] === a.id) slots[i] = '';
      }
      slots[slot - 1] = a ? a.id : '';
      me.emotes = slots;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'animpack.equip') {   // wear an animation pack you own (id '' = back to the normal animations)
      const id = str(args, 'id');
      if (id) {
        const a = this.assets.get(id);
        if (!a || a.kind !== 'animpack') return fail('That animation pack doesn\'t exist (any more).');
        if (!me.owned.includes(a.id)) return fail('Get it from the catalog first.');
        me.animPack = a.id;
      } else delete me.animPack;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'gear.equip') {   // put gear you own in (or take it out of) your backpack for games
      const on = args.on !== false;
      const a = this.assets.get(str(args, 'id'));
      const id = a ? a.id : str(args, 'id');
      me.gear = (me.gear || []).filter((g) => g !== id && me.owned.includes(g));
      if (on) {
        if (!a || a.kind !== 'gear') return fail('That gear doesn\'t exist (any more).');
        if (!me.owned.includes(id)) return fail('Get it from the catalog first.');
        me.gear.push(id);
      }
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'thumb.set') {
      // A picture of a game (Studio sends one when publishing): a PNG or JPG, up to 400 KB.
      const a = this.assets.get(str(args, 'id'));
      if (!a) return fail('That doesn\'t exist (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('You can only change pictures of your own things.');
      // Catalog items aren't given pictures: everyone sees the item itself, drawn from its
      // real shape (so a picture can never be swapped for something it isn't).
      // (Emotes and animation packs can't be drawn from a shape: staff give them a render of the move.)
      if (isCatalogItem(a.kind) && !(isEmoteItem(a.kind) && this.isStaff(me))) return fail('Catalog items don\'t take pictures: they\'re shown as the item itself.');
      let data;
      try { data = b64ToBytes(str(args, 'data')); } catch { return fail('The picture got scrambled. Try again.'); }
      const png = data.length > 8 && [0x89, 0x50, 0x4e, 0x47].every((v, i) => data[i] === v);
      const jpg = data.length > 3 && data[0] === 0xff && data[1] === 0xd8;
      if (!png && !jpg) return fail('Pictures must be .png or .jpg.');
      if (data.length > 400 * 1024) return fail('That picture is too big (the most is 400 KB).');
      this.writeFile('thumb:' + a.id, data);
      a.thumb = t;
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a) });
    }
    if (name === 'icon.set') {
      // A game's icon: a small square picture (PNG or JPG, up to 200 KB).
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('You can only change your own games.');
      let data;
      try { data = b64ToBytes(str(args, 'data')); } catch { return fail('The picture got scrambled. Try again.'); }
      const png = data.length > 8 && [0x89, 0x50, 0x4e, 0x47].every((v, i) => data[i] === v);
      const jpg = data.length > 3 && data[0] === 0xff && data[1] === 0xd8;
      if (!png && !jpg) return fail('Icons must be .png or .jpg.');
      if (data.length > 200 * 1024) return fail('That icon is too big (the most is 200 KB).');
      this.writeFile('icon:' + a.id, data);
      a.icon = t;
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a) });
    }
    // Screenshots on a game's page: the creator (or staff) adds up to kMaxShots, deletes them
    // and puts them in order. The page shows them, in that order, after the thumbnail.
    if (name === 'shots.add' || name === 'shots.delete' || name === 'shots.order') {
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('You can only change your own games.');
      a.shots = a.shots || [];
      if (name === 'shots.add') {
        if (a.shots.length >= kMaxShots) return fail('A game can have ' + kMaxShots + ' screenshots. Delete one first.');
        let data;
        try { data = b64ToBytes(str(args, 'data')); } catch { return fail('The picture got scrambled. Try again.'); }
        const type = pictureType(data);
        if (!type) return fail('Screenshots must be .png, .jpg or .webp pictures.');
        if (data.length > kShotSize) return fail('That screenshot is too big (the most is ' + (kShotSize >> 20) + ' MB). Try a smaller picture, or save it as a .jpg.');
        const sh = { id: randomHex(6), at: t, type };
        this.writeFile('shot:' + a.id + ':' + sh.id, data);
        a.shots.push(sh);
      } else if (name === 'shots.delete') {
        const i = a.shots.findIndex((x) => x.id === str(args, 'shot'));
        if (i < 0) return fail('That screenshot is already gone.');
        this.sql.exec('DELETE FROM files WHERE id = ?', 'shot:' + a.id + ':' + a.shots[i].id);
        a.shots.splice(i, 1);
        if (a.creator !== me.id) this.staffDid(me, 'screenshot', 'Deleted a screenshot of the game "' + a.name + '"', a.creator);
      } else {
        const order = Array.isArray(args.order) ? args.order.map(String) : [];
        const have = a.shots.map((x) => x.id);
        if (order.length !== have.length || new Set(order).size !== order.length || !order.every((x) => have.includes(x)))
          return fail('The screenshots changed while you were moving them. Reload the page and try again.');
        a.shots = order.map((x) => a.shots.find((y) => y.id === x));
      }
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a), shots: a.shots.map((x) => x.id) });
    }
    if (name === 'shots.get') {
      // One screenshot's picture (the website shows them from /shot/<game>/<screenshot> instead).
      const a = this.assets.get(str(args, 'id'));
      const sh = a && a.kind === 'game' && (a.shots || []).find((x) => x.id === str(args, 'shot'));
      const data = sh ? this.readFile('shot:' + a.id + ':' + sh.id) : null;
      return data ? okay({ data: bytesToB64(data), type: sh.type }) : fail('No picture.');
    }
    if (name === 'game.settings') {
      // Configure a game from the website: name, description and who can play it.
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('You can only change your own games.');
      if ('name' in args) {
        const title = say(str(args, 'name'), 50);
        if (!title) return fail('Give it a name.');
        if (nameIsReserved(title) && !this.isOfficial(me)) return fail('That name belongs to Guts&Bolts.');
        a.name = title;
      }
      if ('description' in args) a.description = say(str(args, 'description'), 1000, true);
      if ('access' in args) {
        const access = str(args, 'access');
        if (!ACCESS.includes(access)) return fail('Pick public, friends, testers or private.');
        const was = a.access || 'public';
        a.access = access;
        if (was === 'testers' && access === 'public') this.testersLaunched(a, me);   // testers.js
      }
      if ('genres' in args) {
        const picked = Array.isArray(args.genres) ? [...new Set(args.genres.filter((x) => GENRES.includes(x)))] : [];
        if (picked.length > 3) return fail('Pick up to 3 genres.');
        a.genres = picked;
      }
      if ('maxPlayers' in args) a.maxPlayers = clamp(num(args, 'maxPlayers'), 2, kMostPlayers);
      if ('allowGear' in args) a.allowGear = args.allowGear === true;
      if ('http' in args) a.httpOn = args.http === true;   // web requests from its server scripts (game-web.js)
      if ('comments' in args) a.commentsOff = args.comments === false;
      if ('privatePrice' in args) a.privatePrice = clamp(num(args, 'privatePrice'), 0, kMaxPrivatePrice);
      if ('lyreto' in args && !this.setLyreto('game', a, str(args, 'lyreto'))) return fail('That isn\'t a Lyreto link. Copy your server\'s invite link in Lyreto: it starts with https://lyreto.com/');
      if ('group' in args) {   // put the game in one of your groups (its sales go to the group), or '' to take it out
        const gid = str(args, 'group');
        if (gid) {
          const g = this.groups.get(gid);
          if (!g) return fail('That group doesn\'t exist (any more).');
          if (!this.groupCan(g, me, 'games') && !this.isStaff(me)) return fail('You need the "Add games" permission in ' + g.name + '.');
        }
        a.group = gid;
      }
      a.updated = t;
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    // --- Classic profile: "About me" and "Right now I'm..." ---
    if (name === 'profile.set') {
      if (me.userId === 0) return fail('Sign up first.');
      if ('blurb' in args) { me.blurb = say(str(args, 'blurb'), kMaxBlurb, true); me.profileEdited = t; }   // (profileEdited: the sitemap's date, seo.js)
      if ('status' in args) {
        const text = say(str(args, 'status'), kMaxStatus);
        if (text) {
          if (me.statusDay !== today) { me.statusDay = today; me.statusesToday = 0; }
          if (me.statusesToday >= kStatusesPerDay) return fail('That\'s enough status updates for today.');
          me.statusesToday++;
          me.posts = [{ text, at: t }, ...(me.posts || [])].slice(0, kMaxPosts);
        }
      }
      this.saveUser(me);
      return okay({ me: this.meJson(me), blurb: me.blurb || '', status: (me.posts || [])[0] || null });
    }
    // My Feed: what your friends and the people you follow said lately (newest first).
    if (name === 'feed.list') {
      if (me.userId === 0) return okay({ feed: [] });
      const ids = new Set([me.id, ...me.friends, ...(me.following || [])]);
      const feed = [];
      for (const id of ids) {
        const u = this.users.get(id);
        if (!u || u.banned || this.blocks(me, u)) continue;
        for (const post of (u.posts || []).slice(0, 5))
          feed.push({ text: post.text, at: post.at, user: { id: u.id, userId: u.userId, name: u.name, verified: this.isVerified(u), club: this.clubOf(u), avatar: u.avatar || null } });
      }
      // What's new in the games you favourited (their creators' update notes).
      const faved = (me.favorites || []).map((id) => this.assets.get(id)).filter((a) => a && a.kind === 'game' && this.canPlay(a, me));
      feed.push(...gameLogFeed(faved, t));
      feed.sort((x, y) => y.at - x.at);
      // What they've been up to (playing, making, badges) comes from Supabase: see supabaseFollowUp.
      const others = [...ids].filter((id) => id !== me.id).slice(0, 150);
      if (others.length && this.env.SUPABASE_URL && this.env.SUPABASE_SECRET_KEY) return okay({ feed: feed.slice(0, 40), supabase: { feed: others } });
      return okay({ feed: feed.slice(0, 40) });
    }
    // --- Saved outfits: your whole look (colours, hat, what you wear), kept to put back on later ---
    if (name.startsWith('outfit.')) {
      if (me.userId === 0) return fail('Sign up first.');
      const outfits = me.outfits || (me.outfits = []);
      const find = () => outfits.find((o) => o.id === str(args, 'id'));
      const list = () => okay({ outfits: me.outfits.map((o) => ({ id: o.id, name: o.name, avatar: o.avatar, created: o.created,
        wearing: this.wearableList(o.avatar.wearing || []) })), me: this.meJson(me) });
      if (name === 'outfit.list') return list();
      if (name === 'outfit.save') {
        if (!me.avatar) return fail('Change your look first, then save it as an outfit.');
        const title = say(str(args, 'name'), 40) || 'Outfit ' + (outfits.length + 1);
        const old = find();
        if (old) { old.avatar = JSON.parse(JSON.stringify(me.avatar)); old.name = title; }
        else {
          if (outfits.length >= kMaxOutfits) return fail('You have ' + kMaxOutfits + ' outfits. Delete one first.');
          outfits.unshift({ id: randomHex(6), name: title, avatar: JSON.parse(JSON.stringify(me.avatar)), created: t });
        }
        this.saveUser(me);
        return list();
      }
      const o = find();
      if (!o) return fail('That outfit isn\'t there any more.');
      if (name === 'outfit.wear') {
        // Things you've sold or traded away since are left off.
        me.avatar = Object.assign(JSON.parse(JSON.stringify(o.avatar)), { updated: t });
        me.avatar.wearing = (me.avatar.wearing || []).filter((id) => this.canWear(me, id));
        this.saveUser(me);
        return list();
      }
      if (name === 'outfit.rename') {
        const title = say(str(args, 'name'), 40);
        if (!title) return fail('Give it a name.');
        o.name = title;
        this.saveUser(me);
        return list();
      }
      if (name === 'outfit.delete') {
        me.outfits = outfits.filter((x) => x !== o);
        this.saveUser(me);
        return list();
      }
      return fail('Unknown request.');
    }
    // --- Favourite games, and the ones you played last ("Continue playing") ---
    if (name === 'game.favorite') {
      if (me.userId === 0) return fail('Sign up first.');
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      const favs = me.favorites || (me.favorites = []);
      const had = favs.includes(a.id), want = args.on !== false;
      if (want && !had) {
        if (favs.length >= kMaxFavorites) return fail('You have ' + kMaxFavorites + ' favourites. Take one off first.');
        favs.unshift(a.id); a.favorites = (a.favorites || 0) + 1;
        this.tally(a, 'favs');   // (Create > Stats: favourites over time, creator-dashboard.js)
      } else if (!want && had) {
        me.favorites = favs.filter((x) => x !== a.id); a.favorites = Math.max(0, (a.favorites || 0) - 1);
        this.tally(a, 'unfavs');
      }
      this.saveUser(me); this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    // Favourite catalog items (a wishlist): hats, clothes, gear, anything in the catalog. The
    // catalog's "Most Favorited" counts them. (src/server/ServerItems.cpp has the same.)
    if (name === 'item.favorite') {
      if (me.userId === 0) return fail('Sign up first.');
      const a = this.assets.get(str(args, 'id'));
      const favs = me.itemFavorites || (me.itemFavorites = []);
      const had = favs.includes(a && a.id), want = args.on !== false;
      if (!a || (!isCatalogItem(a.kind) && !this.auctionOpen(a, t) && !(had && !want)) || !this.canPlay(a, me))
        return fail('That item doesn\'t exist (any more).');
      if (want && !had) {
        if (favs.length >= kMaxItemFavorites) return fail('You have ' + kMaxItemFavorites + ' favourite items. Take one off first.');
        favs.unshift(a.id); a.favorites = (a.favorites || 0) + 1;
        this.tally(a, 'favs');
      } else if (!want && had) {
        me.itemFavorites = favs.filter((x) => x !== a.id); a.favorites = Math.max(0, (a.favorites || 0) - 1);
        this.tally(a, 'unfavs');
      }
      this.saveUser(me); this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    if (name === 'games.mine') {   // which: "recent" (Continue playing) or "favorites"
      const ids = str(args, 'which') === 'favorites' ? (me.favorites || []) : (me.recent || []);
      const games = ids.map((id) => this.assets.get(id)).filter((a) => a && a.kind === 'game' && this.canPlay(a, me));
      return okay({ assets: games.slice(0, clamp(num(args, 'limit') || 30, 1, 200)).map((a) => this.publicAsset(a, me)) });
    }
    // --- Chat conversations and parties (kept separate from the old inbox). ---
    if (name.startsWith('party.')) {
      if (me.userId === 0) return fail('Sign up first.');
      me.chats = Array.isArray(me.chats) ? me.chats : [];
      me.partyInvites = Array.isArray(me.partyInvites) ? me.partyInvites : [];
      const person = (u) => ({ id: u.id, userId: u.userId, name: u.username || u.name, verified: this.isVerified(u), club: this.clubOf(u) });
      const findChat = (u, id) => (u.chats || []).find((x) => x.id === id) || null;
      const syncChat = (chat) => {
        for (const member of chat.members || []) {
          const u = this.users.get(member.id);
          if (!u || u.userId === 0) continue;
          u.chats = Array.isArray(u.chats) ? u.chats : [];
          const i = u.chats.findIndex((x) => x.id === chat.id);
          if (i < 0) u.chats.unshift(structuredClone(chat)); else u.chats[i] = structuredClone(chat);
          u.chats = u.chats.slice(0, 100);
          this.saveUser(u);
        }
      };
      const removeInvite = (u, id) => {
        u.partyInvites = (u.partyInvites || []).filter((x) => x.id !== id);
        this.saveUser(u);
      };
      if (name === 'party.list') return okay({ chats: me.chats, invites: me.partyInvites, me: this.meJson(me) });
      if (name === 'party.create') {
        const ids = Array.isArray(args.members) ? [...new Set(args.members.map((x) => String(x).slice(0, 80)))].filter((x) => x && x !== me.id) : [];
        if (!ids.length) return fail('Choose at least one friend to invite.');
        if (ids.length > 19) return fail('A party can have up to 20 people, including you.');
        const invitees = [];
        for (const id of ids) {
          const u = this.users.get(id);
          if (!u || u.userId === 0 || !me.friends.includes(u.id)) return fail('Parties can only be created with your friends.');
          if (u.banned || this.blocks(me, u) || this.blocks(u, me)) return fail('You cannot invite someone you have blocked or who has blocked you.');
          if (!this.allows(this.privacyOf(u).messages, me, u)) return fail(u.name + ' does not accept messages from you.');
          invitees.push(u);
        }
        const id = 'p-' + randomHex(8), title = say(str(args, 'title'), 60) || invitees.map((u) => u.username || u.name).join(', ');
        const chat = { id, title, owner: me.id, members: [person(me)], messages: [], readAt: { [me.id]: now() }, created: now(), updated: now() };
        me.chats.unshift(chat); me.chats = me.chats.slice(0, 100); this.saveUser(me);
        for (const u of invitees) {
          u.partyInvites = [{ id, owner: me.id, ownerName: me.username || me.name, title, at: now() }, ...(u.partyInvites || []).filter((x) => x.id !== id)].slice(0, 50);
          this.saveUser(u);
          this.notify(u, 'party', (me.username || me.name) + ' invited you to a party: ' + title, id);
          this.livePing(u, 'chat');
        }
        return okay({ chat, me: this.meJson(me) });
      }
      if (name === 'party.respond') {
        const invite = me.partyInvites.find((x) => x.id === str(args, 'id'));
        if (!invite) return fail('That party invitation is no longer available.');
        if (args.accept !== true) { removeInvite(me, invite.id); return okay({ declined: true, me: this.meJson(me) }); }
        const owner = this.users.get(invite.owner), chat = owner && findChat(owner, invite.id);
        if (!chat || !chat.members.some((x) => x.id === invite.owner)) { removeInvite(me, invite.id); return fail('That party has ended.'); }
        if (owner.banned || me.banned || !(owner.friends || []).includes(me.id) || this.blocks(me, owner) || this.blocks(owner, me) ||
            !this.allows(this.privacyOf(owner).messages, me, owner)) { removeInvite(me, invite.id); return fail('You can no longer join that party.'); }
        if (chat.members.length >= 20) { removeInvite(me, invite.id); return fail('That party is full.'); }
        if (chat.members.some((x) => x.id === me.id)) { removeInvite(me, invite.id); return okay({ chat, me: this.meJson(me) }); }
        chat.members.push(person(me)); chat.readAt = chat.readAt || {}; chat.readAt[me.id] = now(); chat.updated = now();
        removeInvite(me, invite.id); syncChat(chat); this.chatPing(chat);
        return okay({ chat, me: this.meJson(me) });
      }
      const chatId = str(args, 'id');
      const chat = findChat(me, chatId);
      if (!chat || !chat.members.some((x) => x.id === me.id)) return fail('That conversation is no longer available.');
      if (name === 'party.read') {
        chat.readAt = chat.readAt || {}; chat.readAt[me.id] = now(); syncChat(chat);
        return okay({ chat, me: this.meJson(me) });
      }
      if (name === 'party.send' || name === 'party.game') {
        for (const member of chat.members) {
          if (member.id === me.id) continue;
          const other = this.users.get(member.id);
          if (other && (this.blocks(me, other) || this.blocks(other, me))) return fail('You cannot message this party because of a block.');
        }
        let message;
        if (name === 'party.game') {
          const game = this.assets.get(str(args, 'game'));
          if (!game || game.kind !== 'game' || !this.canPlay(game, me)) return fail('That game is not available to play.');
          if (me.messageDay !== today) { me.messageDay = today; me.messagesToday = 0; }
          if (me.messagesToday >= kMessagesPerDay) return fail('That is ' + kMessagesPerDay + ' messages today. Try again tomorrow.');
          me.messagesToday++;
          message = { id: randomHex(8), from: me.id, name: me.username || me.name, body: 'Invited everyone to play ' + game.name + '.', game: game.id, at: now() };
        } else {
          const body = say(str(args, 'body'), 1000, true);
          if (!body) return fail('Write a message first.');
          if (me.messageDay !== today) { me.messageDay = today; me.messagesToday = 0; }
          if (me.messagesToday >= kMessagesPerDay) return fail('That is ' + kMessagesPerDay + ' messages today. Try again tomorrow.');
          me.messagesToday++;
          message = { id: randomHex(8), from: me.id, name: me.username || me.name, body, at: now() };
        }
        chat.messages = [...(chat.messages || []), message].slice(-200);
        chat.updated = now(); syncChat(chat);
        this.chatPosted(chat, message);   // live pings, and the Lyreto gateway (chats.js)
        return okay({ chat, me: this.meJson(me) });
      }
      if (name === 'party.react') {   // emoji on one message, on or off (everyone in the chat sees it)
        const m = (chat.messages || []).find((x) => x.id === str(args, 'message'));
        if (!m || m.system) return fail('That message is gone.');
        const bad = toggleReaction(m, str(args, 'emoji'), me.id, this.ownsCosmetic(me, str(args, 'emoji')));
        if (bad) return fail(bad);
        syncChat(chat); this.chatPing(chat);
        return okay({ chat, me: this.meJson(me) });
      }
      if (name === 'party.invite') {
        if (chat.owner !== me.id) return fail('Only the party owner can invite people.');
        const u = this.users.get(str(args, 'user'));
        if (!u || u.userId === 0 || !me.friends.includes(u.id)) return fail('You can only invite friends.');
        if (chat.members.some((x) => x.id === u.id)) return fail('That player is already in the party.');
        if (chat.members.length >= 20) return fail('That party is full.');
        if (u.banned || this.blocks(me, u) || this.blocks(u, me) || !this.allows(this.privacyOf(u).messages, me, u)) return fail('You cannot invite that player.');
        u.partyInvites = [{ id: chat.id, owner: me.id, ownerName: me.username || me.name, title: chat.title, at: now() }, ...(u.partyInvites || []).filter((x) => x.id !== chat.id)].slice(0, 50);
        this.saveUser(u); this.notify(u, 'party', (me.username || me.name) + ' invited you to a party: ' + chat.title, chat.id);
        return okay({ chat });
      }
      if (name === 'party.rename') {
        if (chat.owner !== me.id) return fail('Only the party owner can rename this party.');
        const title = say(str(args, 'title'), 60);
        if (!title) return fail('Give the party a name.');
        chat.title = title; chat.updated = now(); syncChat(chat); return okay({ chat });
      }
      if (name === 'party.kick' || name === 'party.leave') {
        const target = name === 'party.leave' ? me.id : str(args, 'user');
        if (name === 'party.kick' && chat.owner !== me.id) return fail('Only the party owner can remove people.');
        if (name === 'party.kick' && target === me.id) return fail('Use Leave party to leave.');
        if (!chat.members.some((x) => x.id === target)) return fail('That player is not in this party.');
        if (name === 'party.leave' && target === chat.owner && chat.members.length > 1) chat.owner = chat.members.find((x) => x.id !== target).id;
        chat.members = chat.members.filter((x) => x.id !== target);
        const leaving = this.users.get(target);
        if (leaving) { leaving.chats = (leaving.chats || []).filter((x) => x.id !== chat.id); this.saveUser(leaving); }
        if (!chat.members.length) return okay({ left: true });
        chat.updated = now(); syncChat(chat); this.chatPing(chat); return okay({ chat, left: target === me.id });
      }
      return fail('Unknown party request.');
    }
    // --- Private messages (an inbox, like old Roblox). Guests can't send or get them. ---
    if (name === 'message.send') {
      if (me.userId === 0) return fail('Sign up first.');
      const want = str(args, 'to');
      const them = /^#?[0-9]+$/.test(want) ? this.findUserId(Number(want.replace('#', ''))) : this.findPerson(want);
      if (!them || them.userId === 0) return fail('There\'s no account with that ID on this server.');
      if (them.id === me.id) return fail('You can\'t send a message to yourself.');
      if (them.banned || this.blocks(me, them)) return fail('You can\'t send messages to that account.');
      if (!this.allows(this.privacyOf(them).messages, me, them)) {
        return fail(this.privacyOf(them).messages === 'friends' ? them.name + ' only gets messages from friends.' : them.name + ' doesn\'t get messages.');
      }
      const subject = say(str(args, 'subject'), 80) || '(no subject)';
      const body = say(str(args, 'body'), 2000, true);
      if (!body) return fail('Write something first.');
      if (me.messageDay !== today) { me.messageDay = today; me.messagesToday = 0; }
      if (me.messagesToday >= kMessagesPerDay) return fail('That\'s ' + kMessagesPerDay + ' messages today. Try again tomorrow.');
      me.messagesToday++;
      const id = randomHex(8);
      them.inbox = [{ id, from: me.id, subject, body, at: t, read: false }, ...(them.inbox || [])].slice(0, kMaxInbox);
      this.livePing(them);
      me.sent = [{ id, to: them.id, subject, body, at: t }, ...(me.sent || [])].slice(0, kMaxSent);
      this.saveUser(me, them);
      return okay({ me: this.meJson(me) });
    }
    // The bell: newest first, and mark them all read.
    if (name === 'notes.list') return okay({ notes: me.notes || [], me: this.meJson(me) });
    if (name === 'notes.read') {
      for (const n of me.notes || []) n.read = true;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'message.list') {   // box: "inbox" or "sent"
      if (me.userId === 0) return okay({ messages: [], me: this.meJson(me) });
      const sent = str(args, 'box') === 'sent';
      const who = (id) => { const u = this.users.get(id); return u ? { id: u.id, userId: u.userId, name: u.name, verified: this.isVerified(u), club: this.clubOf(u) } : { id, userId: 0, name: '?' }; };
      const messages = (sent ? (me.sent || []) : (me.inbox || [])).map((m) => ({ id: m.id, subject: m.subject, body: m.body, at: m.at,
        read: sent ? true : !!m.read, from: sent ? who(me.id) : who(m.from), to: sent ? who(m.to) : who(me.id) }));
      return okay({ messages, me: this.meJson(me) });
    }
    if (name === 'message.read' || name === 'message.delete') {
      const box = str(args, 'box') === 'sent' ? 'sent' : 'inbox';
      const list = me[box] || [];
      const m = list.find((x) => x.id === str(args, 'id'));
      if (!m) return fail('That message isn\'t there any more.');
      if (name === 'message.read') m.read = true;
      else me[box] = list.filter((x) => x !== m);
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'game.vote') {
      // Thumbs up or down, like Roblox; you have to have played it first.
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      if (!this.canPlay(a, me)) return fail(this.noPlay(a));   // (a game staff took down, or one you can't see)
      if (!(me.played || []).includes(a.id) && a.creator !== me.id) return fail('Play the game first, then you can vote.');
      const v = Math.sign(num(args, 'vote'));
      a.votes = a.votes || {};
      const old = a.votes[me.id] || 0;
      if (old === 1) a.likes--; else if (old === -1) a.dislikes--;
      if (v === 0) delete a.votes[me.id]; else a.votes[me.id] = v;
      a.likes = (a.likes || 0) + (v === 1 ? 1 : 0);
      a.dislikes = (a.dislikes || 0) + (v === -1 ? 1 : 0);
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    if (name === 'model.vote') {
      // Thumbs up or down on a Library model: one vote each (vote 0 takes it back). You have to
      // have inserted it first (Studio's Toolbox, or a script's require), and not on your own.
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'model') return fail('That model doesn\'t exist (any more).');
      if (!this.canPlay(a, me)) return fail(this.noPlay(a));
      if (a.creator === me.id) return fail('You can\'t rate your own model.');
      if (!(me.usedModels || []).includes(a.id)) return fail('Insert it in Studio first (from the Toolbox), then you can rate it.');
      const v = Math.sign(num(args, 'vote'));
      a.votes = a.votes || {};
      const old = a.votes[me.id] || 0;
      a.likes = (a.likes || 0) - (old === 1 ? 1 : 0) + (v === 1 ? 1 : 0);
      a.dislikes = (a.dislikes || 0) - (old === -1 ? 1 : 0) + (v === -1 ? 1 : 0);
      if (v === 0) delete a.votes[me.id]; else a.votes[me.id] = v;
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me), used: true });
    }
    // --- Comments under a game, newest first. Anyone can read; signed-up players can write. ---
    if (name === 'comments.list' || name === 'comments.post' || name === 'comments.delete') {
      const a = this.assets.get(str(args, 'game'));
      if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      if (!this.canPlay(a, me)) return fail(this.noPlay(a));
      const list = a.comments || (a.comments = []);
      const mod = a.creator === me.id || this.isStaff(me);
      if (name === 'comments.post') {
        if (me.userId === 0) return fail('Sign up to comment.');
        if (a.commentsOff) return fail('Comments are turned off for this game.');
        const owner = this.users.get(a.creator);
        if (owner && this.blocks(me, owner)) return fail('You can\'t comment on this game.');
        const text = say(str(args, 'text'), kCommentLength);
        if (!text) return fail('Write something first.');
        const key = 'c:' + me.id;
        if (t - (this.lastPost.get(key) || 0) < kCommentCooldown) return fail('Slow down a little - wait a few seconds between comments.');
        this.lastPost.set(key, t);
        list.unshift({ id: randomHex(6), by: me.id, text, at: t });
        if (list.length > kMaxComments) list.length = kMaxComments;
        this.saveAsset(a);
        if (owner && owner.id !== me.id) this.notify(owner, 'comment', me.name + ' commented on ' + a.name + ': "' + text.slice(0, 60) + '"', a.id);
        this.notifyMentions(me, text, 'a comment on ' + a.name, 'game/' + a.id, owner ? [owner.id] : [], (u) => this.canPlay(a, u));   // mentions.js
      }
      if (name === 'comments.delete') {
        const i = list.findIndex((c) => c.id === str(args, 'id'));
        if (i < 0) return fail('That comment is already gone.');
        if (list[i].by !== me.id && !mod) return fail('You can only delete your own comments.');
        if (list[i].by !== me.id && a.creator !== me.id)
          this.staffDid(me, 'comment', 'Deleted a comment on "' + a.name + '": "' + list[i].text.slice(0, 80) + '"', list[i].by);
        list.splice(i, 1);
        this.saveAsset(a);
      }
      // A page of comments: "before" is the id of the last one you already have.
      const before = str(args, 'before'), from = before ? list.findIndex((c) => c.id === before) + 1 : 0;
      const shown = list.slice(from, from + kCommentsPage).filter((c) => !this.blocks(me, this.users.get(c.by)));
      const who = (id) => { const u = this.users.get(id); return u ? { id: u.id, userId: u.userId, name: u.name, verified: this.isVerified(u), club: this.clubOf(u), staff: this.isStaff(u), partner: this.isPartner(u), avatar: u.avatar || null } : { id, userId: 0, name: '?' }; };   // (avatar: their round picture by comments)
      return okay({ comments: shown.map((c) => ({ id: c.id, text: c.text, at: c.at, by: who(c.by), creator: c.by === a.creator,
        canDelete: me.userId !== 0 && (c.by === me.id || mod) })), more: from + kCommentsPage < list.length, off: !!a.commentsOff, count: list.length });
    }
    if (name === 'icon.get') {
      // A game's icon (the app shows it while you connect).
      const a = this.assets.get(str(args, 'id'));
      if (a && !this.canPlay(a, me)) return fail(this.noPlay(a));
      if (!a) return fail('That game doesn\'t exist (any more).');
      const c = this.users.get(a.creator);
      const data = a.icon ? this.readFile('icon:' + a.id) : null;
      return okay({ data: data ? bytesToB64(data) : '', icon: data ? a.icon : 0, name: a.name, creatorName: c ? c.name : '' });
    }
    if (name === 'thumb.get') {
      // (Not for things waiting for a staff check, or private ones: only their creator and staff see those.)
      const a = this.assets.get(str(args, 'id'));
      const data = a && a.thumb && this.canPlay(a, me) ? this.readFile('thumb:' + a.id) : null;
      return data ? okay({ data: bytesToB64(data) }) : fail('No picture.');
    }
    if (name === 'boltworks.status') {
      const registrations = this.getMeta('boltworksWaitlist', []);
      return okay({ registered: registrations.some((entry) => entry.id === me.id), total: registrations.length,
        paid: this.paidTierOf(me), canManage: !!me.stripeCustomer, earlyDiscount: this.earlyDiscountFor(me),
        listClosed: t >= EARLY_LIST_CLOSED });
    }
    if (name === 'club.manage') return this.clubManageOp(me, args);   // club-pay.js
    if (name === 'club.claim') {
      // "Get it free" on a Boltworks Club item (they're usually handed out by themselves already).
      const a = this.assets.get(str(args, 'id'));
      if (!a || !(a.meta && a.meta.clubGift)) return fail('That isn\'t a Boltworks Club item.');
      if (me.owned.includes(a.id)) return okay({ me: this.meJson(me), already: true });
      if (me.banned) return fail('Banned accounts can\'t get items.');
      if (!this.giveClubItems(me, [a])) return fail(this.clubItemNote(a, me));
      return okay({ me: this.meJson(me) });
    }
    if (name === 'boltworks.register') {
      const registrations = this.getMeta('boltworksWaitlist', []);
      if (registrations.some((entry) => entry.id === me.id))
        return okay({ registered: true, already: true });
      if (t >= EARLY_LIST_CLOSED) return fail('The early list closed when memberships launched.');
      registrations.push({ id: me.id, username: me.name, at: t });
      this.sql.exec('INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)', 'boltworksWaitlist', JSON.stringify(registrations));
      return okay({ registered: true, already: false });
    }
    if (name === 'bolts.history') {
      const h = me.ledger.slice(-100).map((e) => Object.assign({ amount: e[0], reason: e[1], time: e[2] },
        /^gift(for|from):/.test(e[3] || '') ? { gift: e[3].startsWith('giftfor:') ? 'sent' : 'got' } : {}));
      return okay({ history: h, me: this.meJson(me) });
    }
    if (name === 'bolts.daily') {
      return this.dailyClaim(me, today);   // 25 Bolts and more for a streak (levels.js)
    }
    if (name === 'bolts.play') {
      if (t - me.lastPlay < 280) return fail('Keep playing!');
      if (me.playDay !== today) { me.playDay = today; me.playEarned = 0; }
      me.lastPlay = t;
      if (me.userId > 0) this.events.played(me, t);   // minutes towards live events' free items
      this.saveUser(me);
      if (me.playEarned >= 50) return fail('That\'s all the Bolts from playing for today.');
      me.playEarned += 5;
      this.add(me, 5, 'Playing games', 'play:' + today);
      return okay({ me: this.meJson(me), got: 5 });
    }
    if (name === 'bolts.redeem') {
      const code = str(args, 'code').replace(/\s/g, '');
      if (!/^BOLTS-/i.test(code)) return this.redeemPromo(me, code);
      const a = code.indexOf('-'), b = a < 0 ? -1 : code.indexOf('-', a + 1), c = b < 0 ? -1 : code.indexOf('-', b + 1);
      if (!code.startsWith('BOLTS-') || c < 0) return fail('That doesn\'t look like a Bolts code.');
      const amount = parseInt(code.slice(a + 1, b), 10) || 0;
      const cn = code.slice(b + 1, c);
      if (amount <= 0 || !verify(this.official, 'gb-bolts:' + amount + ':' + me.id + ':' + cn, code.slice(c + 1)))
        return fail('That code isn\'t valid for your account.');
      if (this.hasRef(me, 'code:' + cn)) return fail('You already used that code.');
      this.add(me, amount, 'Bolts from Guts&Bolts staff', 'code:' + cn);
      return okay({ me: this.meJson(me), got: amount });
    }

    if (name.startsWith('admin.')) {
      if (!this.isStaff(me)) return fail('Only staff can do that.');
      if (name === 'admin.takedown' || name === 'admin.restore' || name === 'admin.takedowns') return this.takedownOp(name, me, args);   // game-takedown.js
      let to = this.findPerson(args.to);
      if (!to && name !== 'admin.find' && isHex(lower(str(args, 'to')), 64, 64)) to = this.user(lower(str(args, 'to')));
      if (name === 'admin.find') {
        const q = lower(cleanText(str(args, 'query'), 64));
        const list = [];
        for (const u of this.users.values()) {
          // Guest sessions have no registered user number and must not fill the staff directory.
          // Filter them before enforcing the result cap so registered accounts remain discoverable.
          if (!u.userId || u.userId <= 0) continue;
          if (list.length >= 40) break;
          const num = /^#?[0-9]+$/.test(q) ? Number(q.replace('#', '')) : -1;
          if (!q || u.userId === num || lower(u.name).includes(q) || u.id.startsWith(q))
            list.push(Object.assign(this.publicUser(u), { badges: this.badgesOf(u) }));   // (so the Staff page can show and take away badges)
        }
        return okay({ users: list });
      }
      // Upload review: new decals, sounds and T-shirts from creators who aren't Verified, oldest first.
      if (name === 'admin.uploads') return okay({ uploads: this.uploadsToReview() });
      if (name === 'admin.review') {
        const a = this.assets.get(str(args, 'id'));
        if (!a || !a.review || a.review === 'removed') return fail('That isn\'t waiting for a check any more.');   // (a taken-down game comes back with admin.restore)
        if (args.ok === true) { delete a.review; delete a.reviewNote; this.recordFriendActivity(this.users.get(a.creator), 'created', a); }
        else { a.review = 'rejected'; a.reviewNote = cleanText(str(args, 'note'), 200); }
        this.notify(this.users.get(a.creator), 'upload', args.ok === true ? a.name + ' passed the staff check. Everyone can see it now.'
          : a.name + ' didn\'t pass the staff check.' + (a.reviewNote ? ' Staff said: "' + a.reviewNote + '"' : ''), a.id);
        a.reviewedBy = me.id;
        this.staffDid(me, 'review', (args.ok === true ? 'Passed ' : 'Rejected ') + KIND_TITLE(a) + ' "' + a.name + '"' + (a.reviewNote ? ' ("' + a.reviewNote + '")' : ''), a.creator);
        this.saveAsset(a);
        return okay({ uploads: this.uploadsToReview() });
      }
      // Featured games: staff pick games for the Featured row on the home page and the Games page.
      if (name === 'admin.feature') {
        const a = this.assets.get(str(args, 'id'));
        if (!a || a.kind !== 'game') return fail('That game doesn\'t exist (any more).');
        const on = args.on !== false;
        if (on && (a.access || 'public') !== 'public') return fail('Only public games can be featured.');
        if (on && !a.featured) this.notify(this.users.get(a.creator), 'featured', 'Your game ' + a.name + ' is featured! Everyone sees it on the home page now.', a.id);
        if (on) a.featured = a.featured || t; else delete a.featured;
        this.staffDid(me, 'feature', (on ? 'Featured' : 'Unfeatured') + ' the game "' + a.name + '"', a.creator);
        this.saveAsset(a);
        return okay({ asset: this.publicAsset(a, me) });
      }
      if (name === 'admin.reports') return okay({ reports: this.reportsJson(str(args, 'status') === 'closed' ? 'closed' : 'open') });
      if (name === 'admin.appeals') return okay({ appeals: this.appealsJson(str(args, 'status') === 'closed' ? 'closed' : 'open') });
      if (name === 'admin.answerAppeal') return this.answerAppeal(me, args);
      if (name === 'admin.tickets') return okay({ tickets: this.ticketsJson(str(args, 'status') === 'closed' ? 'closed' : 'open') });
      if (name === 'admin.replyTicket' || name === 'admin.ticketReset' || name === 'admin.closeTicket') return this.ticketAdminOp(name, me, args);
      if (name === 'admin.mailStatus') return okay({ mail: this.mailStatus() });
      if (name === 'admin.connectApps' || name === 'admin.connectSecret') return this.connectAdmin(name, me, args);
      if (name === 'admin.mailTest') {
        // Send a test email, to check the email settings work (the Staff page shows how it went).
        const to = lower(cleanText(str(args, 'email'), 254));
        if (!isEmail(to)) return fail('That doesn\'t look like an email address.');
        if (!this.canMail) return fail(this.mailStatus().problem);
        this.outbox.push({ to, subject: 'Guts&Bolts test email', text: 'Hi,\n\nIf you can read this, email works on your Guts&Bolts server.\n\n- Guts&Bolts', code: '' });
        return okay({ mail: this.mailStatus() });
      }
      if (name === 'admin.log') {   // the newest 200, or just what one person did or had done to them
        const who = str(args, 'user') ? this.findPerson(str(args, 'user')) : null;
        if (str(args, 'user') && !who) return fail('There\'s no account with that ID on this server.');
        return okay({ log: this.staffLogJson(who ? who.id : '') });
      }
      if (name === 'admin.closeReport') {
        // Staff looked at it: "done" (they did something, like a ban or a warning) or "dismissed" (nothing wrong).
        const outcome = str(args, 'outcome') === 'dismissed' ? 'dismissed' : 'done';
        const r = this.reports.find((x) => x.id === str(args, 'id'));
        if (!r) return fail('That report isn\'t there any more.');
        this.closeReportsAbout(me, r, outcome);
        return okay({ reports: this.reportsJson('open') });
      }
      if (name === 'admin.closeReports') {
        // Bulk review: close many at once (ticked on the Staff page). Each one closes every open
        // report about the same thing, like one at a time. (ServerSafety.cpp has the same.)
        const outcome = str(args, 'outcome') === 'dismissed' ? 'dismissed' : 'done';
        const ids = Array.isArray(args.ids) ? [...new Set(args.ids.filter((x) => typeof x === 'string'))].slice(0, kBulkReports) : [];
        if (!ids.length) return fail('Tick some reports first.');
        let closed = 0;
        for (const id of ids) {
          const r = this.reports.find((x) => x.id === id && x.status === 'open');
          if (r) closed += this.closeReportsAbout(me, r, outcome);
        }
        if (!closed) return fail('Those reports were already closed.');
        return okay({ closed, reports: this.reportsJson('open') });
      }
      if (name === 'admin.promos' || name === 'admin.promoMake' || name === 'admin.promoStop')
        return this.isOfficial(me) ? this.promoAdmin(name, me, args) : fail('Only the official Guts account can do that.');
      if (name === 'admin.roadmapSave' || name === 'admin.roadmapRemove' || name === 'admin.ideaAnswer' || name === 'admin.ideaRemove')
        return this.roadmapAdmin(name, me, args);
      if (name === 'admin.eventSave' || name === 'admin.eventRemove') return this.eventsAdmin(name, me, args);
      if (!to) return fail('There\'s no account with that ID on this server.');
      if (name === 'admin.grant') {
        const key = str(args, 'key'), sig = str(args, 'sig');
        if (!grantValid(this.official, key, to.id, sig)) return fail('That badge signature isn\'t valid.');
        if (CLUB_TIERS.includes(key)) for (const k of CLUB_TIERS) delete to.grants[k];   // one Boltworks Club tier at a time
        to.grants[key] = sig;
        if (CLUB_TIERS.includes(key)) this.giveClubItems(to);   // their tier's Boltworks Club items (club-pay.js)
        this.staffDid(me, 'badge', 'Gave ' + to.name + ' the ' + key + ' badge', to.id);
        this.saveUser(to);
        return okay({ user: this.publicUser(to) });
      }
      if (name === 'admin.revoke') {
        const key = str(args, 'key');
        if (key !== 'verified' && key !== 'partner' && !this.isOfficial(me)) return fail('Only the official account can take that badge away.');
        delete to.grants[key];
        this.staffDid(me, 'unbadge', 'Took the ' + key + ' badge from ' + to.name, to.id);
        this.saveUser(to);
        return okay({ user: this.publicUser(to) });
      }
      if (name === 'admin.resetName') {
        // A username that isn't allowed: it becomes "User 5" (their user number). The old name
        // stays reserved so nobody else can take it, but it isn't kept as one of their past
        // names (those show on the profile, and they could switch back to it).
        if (!to.userId || to.userId <= 0) return fail('They haven\'t signed up, so they have no username.');
        if (this.isOfficial(to)) return fail('The staff account is always Guts.');
        if (this.isStaff(to) && !this.isOfficial(me)) return fail('Only the official Guts account can reset a staff member\'s username.');
        const old = to.username, fresh = 'User ' + to.userId;
        if (old === fresh) return fail('Their username is already ' + fresh + '.');
        to.pastNames = (to.pastNames || []).filter((p) => lower(p) !== lower(old));
        this.takenNames.add(lower(old));
        this.takenNames.add(lower(fresh));
        to.username = fresh;
        to.name = fresh;
        this.dirty.ids = true;
        this.notify(to, 'rename', 'Staff reset your username to ' + fresh + ' because your old one wasn\'t allowed.', '');
        this.staffDid(me, 'rename', 'Reset the username "' + old + '" to ' + fresh, to.id);
        this.saveUser(to);
        return okay({ user: this.publicUser(to) });
      }
      if (!this.isOfficial(me)) return fail('Only the official Guts account can do that.');
      if (name === 'admin.giveBolts') {
        const amount = num(args, 'amount');
        if (amount === 0 || Math.abs(amount) > 10000000) return fail('Pick an amount between 1 and 10,000,000.');
        const why = cleanText(str(args, 'reason'), 80);
        this.add(to, amount, why || (amount > 0 ? 'Bolts from Guts&Bolts staff' : 'Taken by staff'), 'gift:' + randomHex(6));
        this.staffDid(me, 'bolts', (amount > 0 ? 'Gave ' + to.name + ' ' + amount : 'Took ' + -amount + ' from ' + to.name) + ' Bolts' + (why ? ' ("' + why + '")' : ''), to.id);
        return okay({ user: this.publicUser(to), bolts: this.balance(to) });
      }
      if (name === 'admin.ban') {
        const problem = this.setBan(me, to, args.on === undefined ? true : !!args.on, args);
        return problem ? fail(problem) : okay({ user: this.publicUser(to) });
      }
      if (name === 'admin.warn') {
        // A warning: they see it (with the reason) next time they open the app or the site.
        const reason = str(args, 'reason');
        if (!BAN_REASONS[reason]) return fail('Pick a reason for the warning.');
        to.warnings = to.warnings || [];
        to.warnings.push({ id: randomHex(4), reason, note: cleanText(str(args, 'note'), 200), at: now(), seen: false });
        if (to.warnings.length > kMaxWarnings) to.warnings.splice(0, to.warnings.length - kMaxWarnings);
        this.staffDid(me, 'warn', 'Warned ' + to.name + ' (' + (BAN_REASONS[reason] || reason) + ')', to.id);
        this.saveUser(to);
        return okay({ user: this.publicUser(to) });
      }
      return fail('Unknown staff request.');
    }

    if (name === 'upload') {
      const kind = str(args, 'kind');
      if (!KINDS.includes(kind)) return fail('You can\'t upload that kind of thing.');
      const title = say(str(args, 'name'), 50);
      if (!title) return fail('Give it a name.');
      const desc = say(str(args, 'description'), 1000, true);
      const verified = this.isVerified(me);
      if (isAccessory(kind) && !verified && !this.isStaff(me)) return fail('Only Verified creators can make hats and accessories. Shirts and pants are open to everyone!');
      if (kind === 'face' && !this.isOfficial(me)) return fail('Only Guts can make faces.');
      if (kind === 'gear' && !verified && !this.isStaff(me)) return fail('Only Verified creators can upload gear.');
      if (isEmoteItem(kind) && !this.isStaff(me)) return fail('Only Guts&Bolts staff can make emotes and animation packs.');
      if ((kind === 'bundle' || kind === 'bodypart') && !this.isStaff(me)) return fail('Only Guts&Bolts staff can make bundles and body parts.');
      let price = clamp(num(args, 'price'), 0, 1000000);
      if (kind === 'game' || alwaysFree(kind)) price = 0;
      if (price > 0 && !verified) return fail('Only Verified creators can sell things. Upload it for free, or get Verified!');
      if (!verified) {
        if (me.uploadDay !== today) { me.uploadDay = today; me.uploadsToday = 0; }
        if (me.uploadsToday >= kDailyUploadsUnverified)
          return fail('You\'ve uploaded ' + kDailyUploadsUnverified + ' things today. Come back tomorrow (Verified creators have no limit).');
      }
      let data;
      try { data = b64ToBytes(str(args, 'data')); } catch { return fail('The upload got scrambled. Try again.'); }
      if (data.length > maxSize(kind)) return fail('That\'s too big (the most is ' + sizeText(maxSize(kind)) + ').');
      const meta = args.meta && typeof args.meta === 'object' && !Array.isArray(args.meta) ? args.meta : {};
      if (JSON.stringify(meta).length > 4096) return fail('Too much extra information.');
      for (const k of SERVER_META) delete meta[k];
      if (kind === 'audio') {
        const ext = lower(typeof meta.ext === 'string' ? meta.ext : '');
        if (!['mp3', 'wav', 'ogg', 'flac'].includes(ext)) return fail('Audio must be .mp3, .wav, .ogg or .flac.');
        if (!data.length) return fail('That audio file is empty.');
      }
      if (kind === 'decal') {
        const png = data.length > 8 && [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a].every((v, i) => data[i] === v);
        const jpg = data.length > 3 && data[0] === 0xff && data[1] === 0xd8 && data[2] === 0xff;
        if (!png && !jpg) return fail('Decals must be .png or .jpg pictures.');
        meta.ext = png ? 'png' : 'jpg';
        // A picture a player drew in a game (AssetService:PromptPublishImageAsync): free to publish,
        // and it remembers which game it came from. (src/server has the same.)
        if (meta.drawing === true) {
          const from = typeof meta.game === 'string' && /^[A-Za-z0-9_-]{1,80}$/.test(meta.game) ? meta.game : '';
          for (const k of Object.keys(meta)) if (k !== 'ext') delete meta[k];
          meta.drawing = true;
          if (from) meta.game = from;
        } else delete meta.drawing;
      }
      if (kind === 'game' && !isJson(data)) return fail('That isn\'t a Guts&Bolts game file.');
      if (kind === 'game') { const problem = localPathProblem(data); if (problem) return fail(problem); }   // (local-paths.js)
      if (kind === 'plugin' && !data.length) return fail('That plugin is empty.');
      // A plugin's version ("1.2"), shown in the Library. (src/server has the same.)
      if (kind === 'plugin') { const v = say(str(args, 'version'), 20); if (v) meta.version = v; else delete meta.version; }
      if (kind === 'gear') { const problem = gearProblem(data); if (problem) return fail(problem); }
      if (isEmoteItem(kind)) { const problem = emoteProblem(kind, data); if (problem) return fail(problem); }
      // Private unless they ticked "Public" (games pick who can play on their Configure page).
      const access = hasAccess(kind) && kind !== 'game' ? (str(args, 'access') === 'public' ? 'public' : 'private') : undefined;
      if (kind === 'model') {
        if (!isJson(data)) return fail('That isn\'t a Guts&Bolts model.');
        if (access === 'public' && !this.publicModelOk(me)) return fail(this.publicModelLimitText());
      }
      if (kind === 'animation') {
        let anim = null;
        try { anim = JSON.parse(new TextDecoder().decode(data)); } catch { anim = null; }
        if (!anim || anim.format !== 'gbanim' || !anim.clip || typeof anim.clip !== 'object') return fail('That isn\'t a Guts&Bolts animation.');
      }
      delete meta.image; delete meta.model;
      delete meta.color; delete meta.style;   // items don't have a colour: hats are Studio models, clothes are template pictures
      if (isAccessory(kind)) {
        // Made in Studio: the model and where it sits on the body.
        if (!data.length) return fail('Make hats and accessories in Studio\'s Accessory window, then upload them from there.');
        let acc = null;
        try { acc = JSON.parse(new TextDecoder().decode(data)); } catch { acc = null; }
        if (!acc || acc.format !== 'gbaccessory' || !acc.node) return fail('That isn\'t a Guts&Bolts accessory. Make it in Studio\'s Accessory window.');
        meta.model = true;
      }
      if (kind === 'bodypart') {
        const part = String(meta.bodyPart || '');
        if (!BODY_PARTS.includes(part)) return fail('Choose Head, Torso, Left Arm, Right Arm, Left Leg or Right Leg for this body part.');
        let file = null;
        try { file = JSON.parse(new TextDecoder().decode(data)); } catch { file = null; }
        if (!file || file.format !== 'gbbundle' || !file.body || typeof file.body !== 'object') return fail('Body parts must be made in Studio\'s Bundles window.');
        if (Object.keys(file.body).length !== 1 || !file.body[part]) return fail('A standalone body-part item must contain only its selected body part.');
        const body = bundleBody(file.body);
        if (typeof body === 'string') return fail(body);
        for (const k of Object.keys(meta)) delete meta[k];
        meta.bodyPart = part;
        data = new TextEncoder().encode(JSON.stringify({ format: 'gbbundle', body }));
      }
      if (kind === 'bundle') {
        const items = this.bundleItems(meta.items);
        if (typeof items === 'string') return fail(items);
        const headless = meta.headless === true;
        // A new body (Studio's Bundles window) comes in the file: meshes for the rig's parts.
        let body = null;
        if (meta.body === true) {
          let file = null;
          try { file = JSON.parse(new TextDecoder().decode(data)); } catch { file = null; }
          if (!file || typeof file !== 'object' || file.format !== 'gbbundle' || !('body' in file))
            return fail('Make bundles with a new body in Studio\'s Bundles window.');
          body = bundleBody(file.body);
          if (typeof body === 'string') return fail(body);
        }
        if (!items.length && !headless && !body) return fail('Put at least one item in the bundle (or make it a Headless Head).');
        for (const k of Object.keys(meta)) delete meta[k];
        meta.items = items;
        if (headless) meta.headless = true;
        if (body) meta.body = true;
        const file = { format: 'gbbundle', items, headless };
        if (body) file.body = body;
        data = new TextEncoder().encode(JSON.stringify(file));
      }
      if (kind === 'face') {
        if (!pngSize(data)) return fail('Faces must be .png pictures (see-through around the face).');
        meta.image = true;
        meta.ext = 'png';
      }
      if (kind === 'tshirt') {
        const problem = tshirtProblem(data);
        if (problem) return fail(problem);
        meta.image = true;
        meta.ext = pngSize(data) ? 'png' : 'jpg';
      }
      if (kind === 'shirt' || kind === 'pants') {
        if (!data.length) return fail('Pick a picture made from the ' + kind + ' template.');
        const size = pngSize(data);
        if (!size) return fail('Clothing pictures must be .png files made from the template.');
        if (size[0] !== kTemplateW || size[1] !== kTemplateH)
          return fail('Clothing pictures must be ' + kTemplateW + ' x ' + kTemplateH + ' (the template\'s size).');
        meta.image = true;
        meta.ext = 'png';
      }
      const fee = verified || (kind === 'decal' && meta.drawing === true) ? 0 : FEE[kind];
      const licenseWhy = this.licenseSet({ kind }, args);   // a license that isn't on the list (licenses.js), before anything is spent
      if (licenseWhy) return fail(licenseWhy);
      if (fee > 0 && this.balance(me) < fee)
        return fail('Uploading costs ' + fee + ' Bolts, and you have ' + this.balance(me) + '. (It\'s free for Verified creators.)');
      const assetNo = this.nextAssetNum++;
      this.dirty.ids = true;
      const a = { id: String(assetNo), num: assetNo, kind, name: title, description: desc, creator: me.id, price, created: t,
        sales: 0, plays: 0, size: data.length, meta };
      if (access) { a.access = access; if (access === 'public' && kind === 'model') this.countPublicModel(me); }
      if (REVIEWED_KINDS.includes(kind) && !verified && !this.isStaff(me)) a.review = 'pending';
      this.licenseSet(a, args);   // license + how-to note (licenses.js; checked above)
      this.writeFile(a.id, data);
      if (kind === 'game') this.addVersion(a, data, me.id, null);   // version 1 of its history
      if ((kind === 'face' || kind === 'tshirt') && data.length <= 400 * 1024) { this.writeFile('thumb:' + a.id, data); a.thumb = t; }   // its own picture
      this.assets.set(a.id, a);
      this.saveAsset(a);
      if (!a.review) this.recordFriendActivity(me, 'created', a);
      if (!me.owned.includes(a.id)) me.owned.push(a.id);
      if (!verified) me.uploadsToday++;
      if (fee > 0) this.add(me, -fee, 'Upload fee: ' + title, 'upload:' + a.id);
      this.saveUser(me);
      return okay({ asset: this.publicAsset(a), me: this.meJson(me), fee });
    }
    // --- Game passes: perks a game's creator sells for Bolts (like Roblox's). Each pass is its
    // own asset (kind 'gamepass', meta.game = the game), so 'buy' and owning work like any
    // item; game scripts ask 'pass.owned' who has which. (src/server has the same.)
    if (name === 'pass.create' || name === 'pass.edit') {
      const creating = name === 'pass.create';
      const a = creating ? null : this.assets.get(str(args, 'id'));
      // Developer products (kind 'devproduct'): like passes, but bought again and again inside the game
      // (MarketplaceService:PromptProductPurchase), each purchase a receipt the game's scripts hand out.
      const product = creating ? args.product === true : !!a && a.kind === 'devproduct';
      const kindName = product ? 'devproduct' : 'gamepass', what = product ? 'product' : 'pass';
      if (!creating && (!a || (a.kind !== 'gamepass' && a.kind !== 'devproduct'))) return fail('That pass doesn\'t exist (any more).');
      const g = this.assets.get(creating ? str(args, 'game') : (a.meta || {}).game);
      if (!g || g.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      if (g.creator !== me.id && !this.isStaff(me)) return fail('Only the game\'s creator can make or change its passes.');
      if (creating && [...this.assets.values()].filter((x) => x.kind === kindName && (x.meta || {}).game === g.id).length >= kMostPasses)
        return fail('A game can have at most ' + kMostPasses + ' ' + what + (product ? 's.' : 'es.'));
      const title = 'name' in args || creating ? say(str(args, 'name'), 50) : a.name;
      if (!title) return fail('Give the ' + what + ' a name.');
      const price = 'price' in args || creating ? clamp(num(args, 'price'), 0, 1000000) : a.price;
      if (price > 0 && !this.isVerified(me) && !this.isStaff(me)) return fail('Only Verified creators can sell ' + what + (product ? 's' : 'es') + '. Make it free for now, or get Verified!');
      let icon = null;
      if (str(args, 'icon')) {
        try { icon = b64ToBytes(str(args, 'icon')); } catch { return fail('The picture got scrambled. Try again.'); }
        if (!pngSize(icon) && !jpgFile(icon)) return fail('Pass pictures must be .png or .jpg.');
        if (icon.length > 400 * 1024) return fail('That picture is too big (400 KB at most).');
      }
      const t = now();
      let pass = a;
      if (creating) {
        const assetNo = this.nextAssetNum++;
        this.dirty.ids = true;
        pass = { id: String(assetNo), num: assetNo, kind: kindName, name: title, description: '', creator: g.creator, price, created: t,
          sales: 0, plays: 0, size: 0, meta: { game: g.id } };
        this.writeFile(pass.id, new Uint8Array(0));
        this.assets.set(pass.id, pass);
        const owner = this.findUser(g.creator);
        if (!product && owner && !owner.owned.includes(pass.id)) { owner.owned.push(pass.id); this.saveUser(owner); }   // creators have their own passes
      }
      pass.name = title;
      pass.price = price;
      if ('description' in args) pass.description = say(str(args, 'description'), 1000, true);
      if ('offsale' in args) pass.offsaleAt = args.offsale === true ? 1 : 0;   // (1 = off sale since the start of time)
      if (icon) { this.writeFile('thumb:' + pass.id, icon); pass.thumb = t; }
      pass.updated = t;
      this.saveAsset(pass);
      return okay({ asset: this.publicAsset(pass, me) });
    }
    if (name === 'pass.list') {   // (products: true lists the game's developer products instead)
      const gameId = str(args, 'game'), kindName = args.products === true ? 'devproduct' : 'gamepass';
      const list = [...this.assets.values()].filter((x) => x.kind === kindName && (x.meta || {}).game === gameId)
        .sort((x, y) => x.created - y.created)
        .map((x) => ({ ...this.publicAsset(x, me), owned: me.owned.includes(x.id) }));
      return okay({ passes: list });
    }
    if (name === 'pass.owned') {
      // Which of a game's passes someone owns (game scripts: UserOwnsGamePassAsync). Takes a user
      // number or an account id.
      const gameId = str(args, 'game');
      const who = typeof args.user === 'number' ? this.findUserId(args.user) : this.findUser(str(args, 'user'));
      if (!who) return okay({ passes: [] });
      const passes = [...this.assets.values()].filter((x) => x.kind === 'gamepass' && (x.meta || {}).game === gameId && who.owned.includes(x.id))
        .map((x) => ({ id: x.id, num: x.num || 0 }));
      return okay({ passes });
    }
    // Developer products: buying one makes a receipt; the game's scripts (ProcessReceipt, on whoever
    // runs the server) ask for the buyer's waiting receipts and say when each one was handed out.
    if (name === 'product.buy') {
      if (me.userId === 0) return fail('Sign up to buy things.');
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'devproduct') return fail('That product doesn\'t exist (any more).');
      if (this.isOffsale(a)) return fail('That isn\'t for sale right now.');
      if (this.balance(me) < a.price) return fail('You need ' + (a.price - this.balance(me)) + ' more Bolts for that.');
      const receipt = { id: 'r-' + randomHex(6), product: a.id, game: (a.meta || {}).game, price: a.price, at: t, granted: false };
      if (a.price > 0) {
        this.add(me, -a.price, 'Bought ' + a.name, 'product:' + receipt.id);
        this.paySeller(a, me, a.price, 'productsale:' + receipt.id);
      }
      me.receipts = [receipt, ...(me.receipts || [])].slice(0, 200);
      a.sales++;
      this.tally(a, 'sales');
      this.saveAsset(a); this.saveUser(me);
      return okay({ receipt: receipt.id, me: this.meJson(me) });
    }
    if (name === 'product.pending' || name === 'product.grant') {
      // Only the buyer, or whoever runs an online server of that game, may look and say "handed out".
      const gameId = str(args, 'game');
      const who = typeof args.user === 'number' ? this.findUserId(args.user) : this.findUser(str(args, 'user'));
      if (!who) return okay({ receipts: [] });
      const hosts = [...this.sessions.values()].some((x) => x.host === me.id && x.game === gameId);
      if (who.id !== me.id && !hosts) return fail('Only a server of that game can see its receipts.');
      const mine = (who.receipts || []).filter((r) => r.game === gameId);
      if (name === 'product.grant') {
        const r = mine.find((x) => x.id === str(args, 'receipt'));
        if (!r) return fail('There\'s no receipt like that.');
        r.granted = true;
        this.saveUser(who);
        return okay();
      }
      const receipts = mine.filter((r) => !r.granted).reverse().map((r) => {   // oldest first
        const a = this.assets.get(r.product);
        return { id: r.id, product: r.product, num: a ? a.num || 0 : 0, price: r.price, at: r.at };
      });
      return okay({ receipts });
    }
    // --- Game badges: creators make them on their game's page, game scripts award them.
    if (name === 'gamebadge.create' || name === 'gamebadge.delete') {
      const g = this.assets.get(str(args, 'game'));
      if (!g || g.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      if (g.creator !== me.id) return fail('Only the game\'s creator can change its badges.');
      g.badges = g.badges || [];
      if (name === 'gamebadge.delete') {
        g.badges = g.badges.filter((b) => b.id !== str(args, 'badge'));
        this.saveAsset(g);
        return okay({ badges: g.badges });
      }
      if (g.badges.length >= 30) return fail('A game can have up to 30 badges.');
      const title = say(str(args, 'name'), 40);
      if (!title) return fail('Give the badge a name.');
      const col = Array.isArray(args.color) && args.color.length === 3 ? args.color.map((v) => clamp(Number(v) | 0, 0, 255)) : [240, 180, 40];
      const b = { id: 'badge-' + randomHex(5), name: title, description: say(str(args, 'description'), 300, true),
        color: col, created: t, awarded: 0 };
      g.badges.push(b);
      this.saveAsset(g);
      return okay({ badge: b, badges: g.badges });
    }
    if (name === 'gamebadge.award') {
      // Only the host of a live server of the badge's game can award it, and only
      // to someone in that server (BadgeService:AwardBadge in the game's scripts).
      const bid = str(args, 'badge');
      let g = null, b = null;
      for (const a of this.assets.values()) {
        if (a.kind !== 'game' || !a.badges) continue;
        const found = a.badges.find((x) => x.id === bid);
        if (found) { g = a; b = found; break; }
      }
      if (!b) return fail('There\'s no badge with that ID.');
      let session = null;
      for (const s of this.sessions.values()) if (s.host === me.id && s.game === g.id) session = s;
      if (!session) return fail('Badges can only be given in an online server of ' + g.name + '.');
      const who = lower(str(args, 'to'));
      let to = lower(me.name) === who ? me : null;
      for (const p of session.players) {
        const c = this.conns.get(p), u = c && this.users.get(c.account);
        if (!to && u && lower(u.name) === who) to = u;
      }
      if (!to) return fail('That player isn\'t in this server.');
      if (to.userId === 0) return fail('Guests can\'t earn badges. Sign up to collect them!');
      to.gameBadges = to.gameBadges || [];
      if (to.gameBadges.some((x) => x[0] === b.id)) return okay({ already: true, name: b.name });
      to.gameBadges.push([b.id, g.id, t]);
      b.awarded = (b.awarded || 0) + 1;
      this.recordFriendActivity(to, 'badge', g, b.name);
      this.saveUser(to);
      this.saveAsset(g);
      return okay({ awarded: true, name: b.name, player: to.name });
    }
    if (name === 'update') {
      const a = this.assets.get(str(args, 'id'));
      if (!a) return fail('That doesn\'t exist (any more).');
      // Staff can repair catalog accessories for moderation/support; other assets still
      // require the original creator. Keep a staff audit entry for every override.
      const staffAccessoryEdit = a.creator !== me.id && this.isStaff(me) && isAccessory(a.kind);
      if (a.creator !== me.id && !staffAccessoryEdit) return fail('You can only update your own things.');
      if (a.kind === 'bundle' || a.kind === 'bodypart') return fail('Bundles and body parts can\'t be changed once they\'re made. Make a new one instead.');
      let data;
      try { data = b64ToBytes(str(args, 'data')); } catch { return fail('The upload got scrambled. Try again.'); }
      if (data.length > maxSize(a.kind)) return fail('That\'s too big.');
      if (a.kind === 'game' && !isJson(data)) return fail('That isn\'t a Guts&Bolts game file.');
      if (a.kind === 'game') { const problem = localPathProblem(data); if (problem) return fail(problem); }   // (local-paths.js)
      if (a.kind === 'gear') { const problem = gearProblem(data); if (problem) return fail(problem); }
      if (isEmoteItem(a.kind)) { const problem = emoteProblem(a.kind, data); if (problem) return fail(problem); }
      // A 3D accessory made in Studio: a new version of its model (e.g. with its pictures uploaded).
      const model = isAccessory(a.kind) && a.meta && a.meta.model && data.length;
      if (model) {
        let acc = null;
        try { acc = JSON.parse(new TextDecoder().decode(data)); } catch { acc = null; }
        if (!acc || acc.format !== 'gbaccessory' || !acc.node) return fail('That isn\'t a Guts&Bolts accessory.');
      }
      // Games and your own creations (sounds, decals, models, plugins, animations) keep their old
      // versions (version history); uploading the same file again adds none. Everything using its
      // ID gets the new one, and a bad update can be put back with asset.restore.
      let version = 0;
      if (CREATION_KINDS.includes(a.kind)) {
        const old = this.readFile(a.id);
        if (!old || !sameBytes(old, data)) version = this.addVersion(a, data, me.id, old);
      }
      if (!isClothing(a.kind) || model) this.writeFile(a.id, data);
      // A new picture or sound gets checked again.
      if (REVIEWED_KINDS.includes(a.kind) && !isClothing(a.kind) && !this.isVerified(me) && !this.isStaff(me)) { a.review = 'pending'; delete a.reviewNote; }
      const title = say(str(args, 'name'), 50);
      if (title) a.name = title;
      if ('description' in args) a.description = say(str(args, 'description'), 1000, true);
      if (a.kind === 'plugin' && 'version' in args) {   // (a plugin's version, shown in the Library)
        const v = say(str(args, 'version'), 20);
        a.meta = a.meta || {};
        if (v) a.meta.version = v; else delete a.meta.version;
      }
      if ('price' in args && a.kind !== 'game' && !alwaysFree(a.kind)) {
        const price = clamp(num(args, 'price'), 0, 1000000);
        if (price > 0 && !this.isVerified(me)) return fail('Only Verified creators can sell things.');
        a.price = price;
      }
      if (!isClothing(a.kind)) a.size = data.length;
      a.updated = t;
      this.saveAsset(a);
      if (staffAccessoryEdit)
        this.staffDid(me, 'asset-edit', 'Updated catalog accessory "' + a.name + '" (' + a.id + ')', a.creator);
      return okay({ asset: this.publicAsset(a), version: CREATION_KINDS.includes(a.kind) ? this.versionsOf(a).slice(-1)[0].v : undefined, newVersion: !!version });
    }
    // --- Version history: a game's (or a sound's, decal's, model's, plugin's, animation's) creator
    // sees its versions and can put an old one back (it's published again as the newest version;
    // nothing is ever lost by restoring). game.* is the older name, for games only.
    if (name === 'game.versions' || name === 'game.restore' || name === 'asset.versions' || name === 'asset.restore') {
      const a = this.assets.get(str(args, 'id'));
      const games = name.startsWith('game.');
      if (!a || (games ? a.kind !== 'game' : !CREATION_KINDS.includes(a.kind))) return fail(games ? 'That game doesn\'t exist (any more).' : 'That doesn\'t have a version history.');
      if (a.creator !== me.id) return fail('Only its creator can see its versions.');
      if (name.endsWith('.versions')) return okay({ versions: this.versionsJson(a), most: kMaxVersions });
      const want = num(args, 'version'), list = this.versionsOf(a);
      const entry = list.find((x) => x.v === want);
      if (!entry) return fail('That version isn\'t kept any more.');
      if (entry.v === list[list.length - 1].v) return fail('That version is already the live one.');
      const data = this.readFile('ver:' + a.id + ':' + entry.v);
      if (!data) return fail('The server lost that version.');
      const old = this.readFile(a.id);
      const version = this.addVersion(a, data, me.id, old, entry.v);
      this.writeFile(a.id, data);
      a.size = data.length;
      a.updated = t;
      // A sound or picture put back gets checked again (like a new upload would).
      if (REVIEWED_KINDS.includes(a.kind) && !this.isVerified(me) && !this.isStaff(me)) { a.review = 'pending'; delete a.reviewNote; }
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me), version, versions: this.versionsJson(a), most: kMaxVersions });
    }
    if (name === 'list') {
      const kind = str(args, 'kind'), q = lower(cleanText(str(args, 'query'), 64)), creator = lower(str(args, 'creator'));
      const sort = str(args, 'sort'), genre = str(args, 'genre');
      const ownedOnly = args.owned === true;   // your inventory (the Avatar page)
      const auctions = args.auctions === true;   // items up for auction right now (Exclusive ones too)
      const favsOnly = args.favorites === true;   // catalog items you favourited (your wishlist)
      // ids: only these (the better-search matches, run through the same rules as everything else)
      const only = Array.isArray(args.ids) ? new Set(args.ids.filter((x) => typeof x === 'string').slice(0, 200)) : null;
      const publicView = args.publicView === true && this.isStaff(me);   // staff-only preview using player visibility rules
      const found = [...this.assets.values()].filter((a) =>
        (!only || only.has(a.id)) &&
        (!auctions || this.auctionOpen(a, t)) &&
        (sort !== 'featured' || a.featured > 0) &&
        (!kind || a.kind === kind || (kind === 'clothing' && (isCatalogItem(a.kind) || (favsOnly && this.auctionOpen(a, t))))) &&
        (!ownedOnly || me.owned.includes(a.id)) &&
        (!favsOnly || ((isCatalogItem(a.kind) || this.auctionOpen(a, t)) && (me.itemFavorites || []).includes(a.id))) &&
        (!a.exclusive || ownedOnly || auctions || favsOnly || (!publicView && this.isStaff(me))) &&
        (!a.promoOnly || (ownedOnly && me.owned.includes(a.id))) &&   // Promo-only rewards never appear in catalog or auctions
        (!creator || a.creator === creator) && (publicView ? !a.review : this.canPlay(a, me)) &&
        (!genre || (a.genres || []).includes(genre)) &&
        (ownedOnly || ratingAllowed(a, me)) &&   // above your content level limit (ratings.js)
        (!q || only || lower(a.name).includes(q) || lower(a.description || '').includes(q) || (a.genres || []).some((g) => lower(g) === q)));
      const playing = sort === 'playing' ? new Map(found.map((a) => [a.id, this.playingIn(a.id)])) : null;
      const by = {
        popular: (x, y) => (y.plays + y.sales) - (x.plays + x.sales),
        playing: (x, y) => playing.get(y.id) - playing.get(x.id) || y.plays - x.plays,
        // (models: the Wilson score, then the most votes; games: likes pulled towards 50%)
        rated: (x, y) => rankOf(y) - rankOf(x) || (x.kind === 'model' && y.kind === 'model'
          ? ((y.likes || 0) + (y.dislikes || 0)) - ((x.likes || 0) + (x.dislikes || 0)) || y.sales - x.sales : y.plays - x.plays),
        updated: (x, y) => (y.updated || y.created) - (x.updated || x.created),
        featured: (x, y) => y.featured - x.featured,   // picked by staff, newest pick first
        favorited: (x, y) => (y.favorites || 0) - (x.favorites || 0) || (y.plays + y.sales) - (x.plays + x.sales),
        ending: (x, y) => Number(x.auction && x.auction.endsAt || Number.MAX_SAFE_INTEGER) -
          Number(y.auction && y.auction.endsAt || Number.MAX_SAFE_INTEGER) || y.created - x.created,
      }[sort] || ((x, y) => y.created - x.created);
      found.sort(by);
      const offset = Math.max(0, num(args, 'offset'));
      const limit = 'limit' in args ? clamp(num(args, 'limit'), 1, 100) : 60;
      const answer = { assets: found.slice(offset, offset + limit).map((a) => this.publicAsset(a, me)), total: found.length, genres: GENRES };
      // Better search: also ask Supabase for near matches (typos, words in any order), added after
      // these (see supabaseFollowUp). Only for the first page of a search.
      if (q.length >= 2 && !only && !offset && !ownedOnly && !favsOnly && this.env.SUPABASE_URL && this.env.SUPABASE_SECRET_KEY)
        answer.supabase = { search: { q, section: kind === 'clothing' ? 'catalog' : kind || null, args, limit } };
      return okay(answer);
    }
    // A game's leaderboards (its OrderedDataStores), for the game's page. The scores are read
    // from Supabase after this answer (see supabaseFollowUp); here we only check the game.
    if (name === 'game.leaderboards') {
      const a = this.assets.get(str(args, 'id'));
      if (!a || a.kind !== 'game' || !this.canPlay(a, me)) return fail('There\'s no game with that ID (or it\'s private).');
      if (!this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return okay({ boards: [] });
      return okay({ supabase: { leaderboards: a.id } });
    }
    // One asset's page (the Library's "asset ID" pages): what it is, without downloading it.
    // Takes the ID people paste into games too ("gb:decal-..."). (src/server has the same.)
    // What people in a list are wearing (the ids in their avatar.wearing), so the website can draw
    // their 2D avatar pictures in member lists, feeds and chats. (src/server has the same.)
    if (name === 'items.worn') {
      const ids = Array.isArray(args.ids) ? [...new Set(args.ids.filter((x) => typeof x === 'string'))].slice(0, 200) : [];
      return okay({ items: this.wearableList(ids) });
    }
    if (name === 'asset.info') {
      const a = this.assets.get(str(args, 'id').trim().replace(/^gb:/, ''));
      if (a && a.review === 'removed' && !this.isStaff(me)) return gameDeleted();   // game-takedown.js
      if (!a || !this.canPlay(a, me)) return fail('There\'s nothing with that ID (or it\'s private).');
      // used: they've inserted this model, so they can rate it (model.vote).
      return okay({ asset: this.publicAsset(a, me), owned: me.owned.includes(a.id),
        used: a.kind === 'model' ? (me.usedModels || []).includes(a.id) : undefined });
    }
    if (name === 'get') {
      const a = this.assets.get(str(args, 'id'));
      if (!a) return fail('That doesn\'t exist (any more).');
      const mine = me.owned.includes(a.id) || a.creator === me.id;
      if (a.price > 0 && !mine && !this.isStaff(me) && (a.kind === 'plugin' || a.kind === 'audio' || a.kind === 'gear')) return fail('Buy it first.');
      // (Private audio, decals and animations still load by their ID, so games that use them keep working.)
      if (!this.canPlay(a, me) && !(loadsWhenPrivate(a.kind) && !a.review)) return fail(this.noPlay(a));
      const data = this.readFile(a.id);
      if (!data) return fail('The server lost that file.');
      if (a.kind === 'game' && me.userId > 0) {   // "Continue playing" (newest first)
        me.recent = [a.id, ...(me.recent || []).filter((x) => x !== a.id)].slice(0, kMaxRecent);
        this.saveUser(me);
      }
      if (a.kind === 'game' && a.creator !== me.id) {
        a.plays++;
        this.tally(a, 'plays');
        me.played = me.played || [];
        const returning = me.played.includes(a.id);
        if (!returning) { me.played.push(a.id); if (me.played.length > 500) me.played.shift(); this.saveUser(me); }
        this.recordFriendActivity(me, 'playing', a);
        this.markActive(me, 'played');
        // For the creator's "when people play" charts (who played isn't kept, only when).
        this.queueSupabaseEvent('gb_play_events', { id: randomHex(12), game_id: a.id, creator_id: a.creator,
          is_returning: returning && me.userId > 0, is_guest: me.userId === 0, created_at: new Date(t * 1000).toISOString() });
      }
      // A Library model someone else made, fetched to insert (Studio's Toolbox, or require() in a
      // script): now they've used it, so they can give it a thumbs up or down (model.vote).
      if (a.kind === 'model' && a.creator !== me.id && me.userId > 0) {
        const used = me.usedModels || (me.usedModels = []);
        if (!used.includes(a.id)) { used.push(a.id); if (used.length > kMaxUsedModels) used.shift(); this.saveUser(me); }
      }
      return okay({ asset: this.publicAsset(a), data: bytesToB64(data) });
    }
    if (name === 'buy') {
      const a = this.assets.get(str(args, 'id'));
      if (!a) return fail('That doesn\'t exist (any more).');
      if (me.owned.includes(a.id)) return okay({ me: this.meJson(me), already: true });
      if (a.review && a.creator !== me.id) return fail(this.noPlay(a));
      if (a.kind === 'devproduct') return fail('Developer products are bought inside their game.');
      if (a.meta && a.meta.award === 'email') return fail('This hat can\'t be bought: confirm an email in Settings and it\'s yours.');
      if (a.promoOnly) return fail('This item is only available through a promo code.');
      if (a.exclusive) return fail('This is an Exclusive item: it can\'t be bought. It comes from events and gift boxes.');
      if (a.meta && a.meta.clubGift) return fail(this.clubItemNote(a, me));
      if (this.isOffsale(a)) return fail('This item is off sale: it was only for sale for a limited time.' + (a.limited && limitedTypeOf(a) === 'limited_u' ? ' Buy one from a reseller on the item\'s page.' : ''));
      if (a.limited && a.sales >= a.stock) return fail(limitedTypeOf(a) === 'limited_u' ? 'Sold out! Buy one from a reseller on the item\'s page.' : 'Sold out! This Limited cannot be resold.');
      // price: the price the person saw (Fyxa's Allow card sends it). If it changed since, stop and
      // show them the new one instead of spending more than they said yes to. (Server.cpp too.)
      if (typeof args.price === 'number' && args.price !== (a.price || 0))
        return fail('The price changed: it costs ' + (a.price || 0) + ' Bolts now. Look again before you buy.');
      if (a.price > 0) {
        if (this.balance(me) < a.price) return fail('You need ' + (a.price - this.balance(me)) + ' more Bolts for that.');
        this.add(me, -a.price, 'Bought ' + a.name, 'buy:' + a.id);
        this.paySeller(a, me, a.price, 'sale:' + a.id + ':' + randomHex(4));
      }
      a.sales++;
      if (a.creator !== me.id) this.tally(a, 'sales');
      if (a.limited) { a.copies = a.copies || []; a.copies.push({ serial: a.sales, owner: me.id, price: 0 }); }
      me.owned.push(a.id);
      this.giveBundle(me, a);
      this.saveAsset(a); this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'gift.buy') {
      // "Buy as a gift": you pay, a friend gets the item, and the bell tells them (with your note).
      // The same checks as buying it for yourself, plus: friends only, not someone who already has
      // it, and no Limiteds (their numbered copies are only sold, resold and traded, never gifted).
      if (me.userId === 0) return fail('Sign up to buy things.');
      const a = this.assets.get(str(args, 'id'));
      if (!a) return fail('That doesn\'t exist (any more).');
      if (!isCatalogItem(a.kind)) return fail('Only catalog items can be gifts.');
      if (a.review) return fail(this.noPlay(a));
      if (a.meta && a.meta.award === 'email') return fail('This hat can\'t be bought: it\'s given to people who confirm an email.');
      if (a.limited) return fail('Limited items can\'t be gifts. Trade one with your friend instead.');
      if (a.exclusive) return fail('This is an Exclusive item: it can\'t be bought or gifted. It comes from events and gift boxes.');
      if (a.meta && a.meta.clubGift) return fail('Boltworks Club items can\'t be gifts: members get them for free.');
      if (this.isOffsale(a)) return fail('This item is off sale: it was only for sale for a limited time.');
      if (!(a.price > 0)) return fail('This item is free, so your friend can just get it themselves.');
      const to = this.findPerson(args.to);
      if (!to || to.userId === 0) return fail('There\'s no account with that ID on this server.');
      if (to.id === me.id) return fail('That\'s you! Press Buy to get it for yourself.');
      if (!me.friends.includes(to.id)) return fail('You can only send gifts to your friends.');
      if (to.banned || this.blocks(me, to)) return fail('You can\'t send gifts to that account.');
      // (Who owns what stays private when they hid their inventory from you.)
      if (to.owned.includes(a.id)) return fail(this.seesInventory(me, to) ? to.name + ' already has ' + a.name + '.' : 'You can\'t gift this to ' + to.name + '.');
      const note = say(str(args, 'message'), kGiftNote);
      if (this.balance(me) < a.price) return fail('You need ' + (a.price - this.balance(me)) + ' more Bolts for that.');
      const ref = a.id + ':' + to.id + ':' + randomHex(4);
      this.add(me, -a.price, 'Gift for ' + to.name + ': ' + a.name, 'giftfor:' + ref);
      this.paySeller(a, me, a.price, 'sale:' + ref);
      this.add(to, 0, 'Gift from ' + me.name + ': ' + a.name, 'giftfrom:' + ref);   // (in their history, costs them nothing)
      a.sales++;
      if (a.creator !== to.id) this.tally(a, 'sales');
      to.owned.push(a.id);
      this.giveBundle(to, a);
      this.notify(to, 'gift', me.name + ' sent you a gift: ' + a.name + '!' + (note ? ' "' + note + '"' : ''), a.id);
      this.saveAsset(a); this.saveUser(me, to);
      return okay({ me: this.meJson(me), to: this.publicUser(to) });
    }
    if (name === 'model.access') {
      // Make one of your Library things (a model, animation, sound or decal) public or private.
      const a = this.assets.get(str(args, 'id'));
      if (!a || !hasAccess(a.kind) || a.kind === 'game') return fail('That doesn\'t exist (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('You can only change your own things.');
      const access = str(args, 'access') === 'private' ? 'private' : 'public';
      if (access === 'public' && a.access !== 'public' && a.kind === 'model') {
        if (!this.publicModelOk(me)) return fail(this.publicModelLimitText());
        this.countPublicModel(me);
      }
      a.access = access;
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me), me: this.meJson(me) });
    }
    // --- Editing items (their creator or staff) ---
    if (name === 'item.edit') {
      const a = this.assets.get(str(args, 'id'));
      if (!a || !isCatalogItem(a.kind)) return fail('That item doesn\'t exist (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('Only the item\'s creator or staff can change it.');
      const before = { price: a.price || 0, offsale: this.isOffsale(a) };   // (for the wishlist alert)
      if ('name' in args) {
        const title = say(str(args, 'name'), 50);
        if (!title) return fail('Give it a name.');
        a.name = title;
      }
      if ('description' in args) a.description = say(str(args, 'description'), 1000, true);
      if ('price' in args) {
        const price = clamp(num(args, 'price'), 0, 1000000);
        if (price > 0 && !this.isVerified(this.users.get(a.creator) || me) && !this.isStaff(me)) return fail('Only Verified creators can sell things.');
        a.price = price;
      }
      if ('offsaleAt' in args) {   // a timed item: off sale from then on (0 = for sale for good)
        a.offsaleAt = Math.max(0, num(args, 'offsaleAt'));
        a.timedFor = a.timedFor || 'set';
      }
      if ('staffOffsale' in args) {
        if (!this.isStaff(me)) return fail('Only staff can take an item off sale or put it back on sale.');
        a.meta = a.meta || {};
        a.meta.staffOffsale = args.staffOffsale === true;
      }
      let newClubItem = false;
      if ('clubGift' in args) {
        // A Boltworks Club item: free for members of this tier or higher ('' = a normal item). club-pay.js
        if (!this.isStaff(me)) return fail('Only staff can make Boltworks Club items.');
        const tier = str(args, 'clubGift');
        if (tier && !CLUB_TIERS.includes(tier)) return fail('Pick bwc, tbc or obc for a Boltworks Club item.');
        if (tier && !isCatalogItem(a.kind)) return fail('Only catalog items can be Boltworks Club items.');
        if (tier && a.limited) return fail('A Limited can\'t be a Boltworks Club item (its copies are numbered).');
        a.meta = a.meta || {};
        newClubItem = !!tier && a.meta.clubGift !== tier;
        if (tier) a.meta.clubGift = tier; else delete a.meta.clubGift;
      }
      if ('exclusive' in args || 'giftItem' in args) {
        if (!this.isStaff(me)) return fail('Only staff can make items Exclusive or gift boxes.');
        if ('exclusive' in args) a.exclusive = args.exclusive === true;
        if ('giftItem' in args) {
          const want = str(args, 'giftItem').trim().replace(/^gb:/, '');
          if (!want) delete a.giftItem;
          else {
            const g = this.assets.get(want);
            if (!g || !isCatalogItem(g.kind)) return fail('There\'s no item with ID ' + want + ' to put in the gift box.');
            if (g.id === a.id) return fail('A gift box can\'t give itself.');
            if (g.limited) return fail('A gift box can\'t give a Limited item (its copies are numbered).');
            a.giftItem = g.id;
          }
        }
      }
      a.meta = a.meta || {};
      if (a.kind === 'hat' && 'style' in args) a.meta.style = clamp(num(args, 'style'), 1, 3);   // the hat's shape
      const picture = a.kind === 'shirt' || a.kind === 'pants' || a.kind === 'face' || a.kind === 'tshirt';
      if (picture && typeof args.data === 'string' && args.data) {   // a new clothing / face picture
        let data;
        try { data = b64ToBytes(args.data); } catch { return fail('The upload got scrambled. Try again.'); }
        const size = pngSize(data);
        if (a.kind === 'face') {
          if (!size) return fail('Faces must be .png pictures.');
        } else if (a.kind === 'tshirt') {
          const problem = tshirtProblem(data);
          if (problem) return fail(problem);
        } else if (!size || size[0] !== kTemplateW || size[1] !== kTemplateH) return fail('Clothing pictures must be ' + kTemplateW + ' x ' + kTemplateH + ' .png files.');
        if (data.length > maxSize(a.kind)) return fail('That\'s too big.');
        this.writeFile(a.id, data);
        if ((a.kind === 'face' || a.kind === 'tshirt') && data.length <= 400 * 1024) { this.writeFile('thumb:' + a.id, data); a.thumb = t; }
        a.meta.image = true; a.meta.ext = a.kind === 'tshirt' && !size ? 'jpg' : 'png'; a.size = data.length;
      }
      a.updated = t;
      this.saveAsset(a);
      this.wishlistAlert(a, before, me);
      const given = newClubItem ? this.giveClubItemToMembers(a) : 0;   // members who already qualify get it now
      if (given) this.staffDid(me, 'item', 'Made ' + a.name + ' a Boltworks Club item (' + a.meta.clubGift + '); ' + given + ' members got it');
      return okay({ asset: this.publicAsset(a, me), clubGiven: newClubItem ? given : undefined });
    }
    if (name === 'item.give') {
      // Staff hand an item to someone (event prizes, Exclusive hats). Free, and it's theirs for good.
      if (!this.isStaff(me)) return fail('Only staff can give items away.');
      const a = this.assets.get(str(args, 'id'));
      if (!a || !isCatalogItem(a.kind)) return fail('That item doesn\'t exist (any more).');
      if (a.limited) return fail('Limited items can\'t be given away (their copies are numbered).');
      const u = this.findPerson(str(args, 'to'));
      if (!u || u.userId === 0) return fail('There\'s nobody called that.');
      if (u.owned.includes(a.id)) return fail(u.name + ' already has it.');
      u.owned.push(a.id);
      this.giveBundle(u, a);
      a.sales++;
      this.saveAsset(a); this.saveUser(u);
      this.notify(u, 'gift', 'Guts&Bolts staff gave you ' + a.name + '!', a.id);
      this.staffDid(me, 'item', 'Gave ' + a.name + ' to ' + u.name, u.id);
      return okay({ asset: this.publicAsset(a, me), to: u.name });
    }
    if (name === 'item.limited') {
      // Only Guts makes items Limited: a fixed number of numbered copies. People who
      // already have it get the first serial numbers.
      if (!this.isOfficial(me)) return fail('Only Guts can make items Limited.');
      const a = this.assets.get(str(args, 'id'));
      if (!a || !isClothing(a.kind)) return fail('That item doesn\'t exist (any more).');
      if (!canBeLimited(a.kind)) return fail('Only accessories and faces can be Limited (not shirts, pants, audio, decals or models).');
      if (a.creator !== me.id) return fail('Only accessories and faces Guts made can be Limited.');
      const stock = clamp(num(args, 'stock'), 1, 1000000);
      if (!a.limited) {
        a.copies = [];
        let serial = 0;
        for (const u of this.users.values())
          if (u.owned.includes(a.id) && u.id !== a.creator) a.copies.push({ serial: ++serial, owner: u.id, price: 0 });
        a.sales = serial;
        a.limited = true;
        a.meta = a.meta || {};
        a.meta.limitedType = args.limitedType === 'limited' ? 'limited' : 'limited_u';
      }
      if (stock < a.sales) return fail(a.sales + ' copies are already out there: the stock can\'t be less than that.');
      a.stock = stock;
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    if (name === 'item.copies') {
      // A limited item's copies: who has which number, and which are for sale.
      const a = this.assets.get(str(args, 'id'));
      if (!a || !a.limited) return okay({ copies: [] });
      // (Who holds a copy that isn't for sale stays hidden when they hid their inventory from you.)
      const copies = (a.copies || []).map((c) => {
        const u = this.users.get(c.owner), shown = c.price > 0 || !u || this.seesInventory(me, u);
        return { serial: c.serial, price: c.price || 0, owner: shown ? c.owner : '', ownerName: !shown ? 'Hidden' : u ? u.name : '?', mine: c.owner === me.id };
      });
      return okay({ copies });
    }
    // --- Auctions (staff start them on an Exclusive item; anyone signed up bids) ---
    if (name === 'auction.start') {
      if (!this.isStaff(me)) return fail('Only staff can start auctions.');
      const a = this.assets.get(str(args, 'id'));
      if (!a || !isCatalogItem(a.kind)) return fail('That item doesn\'t exist (any more).');
      if (!a.exclusive) return fail('Only Exclusive items can be auctioned. Tick Exclusive on the item first.');
      if (a.limited) return fail('Limited items can\'t be auctioned (their copies are numbered).');
      if (a.review) return fail('This hasn\'t passed the staff check yet, so nobody else can see it to bid.');
      if (this.auctionOpen(a, t)) return fail('This item is already up for auction.');
      const copies = clamp(num(args, 'copies'), 1, kAuctionMostCopies), minBid = clamp(num(args, 'minBid'), 1, kAuctionMostBid);
      const hours = typeof args.hours === 'number' && isFinite(args.hours) ? args.hours : 0;
      if (!(hours >= 1 && hours <= kAuctionMostHours)) return fail('An auction runs for 1 to ' + kAuctionMostHours + ' hours.');
      a.auction = { copies, minBid, startedAt: t, endsAt: t + Math.round(hours * 3600), bids: [], done: false };
      this.staffDid(me, 'auction', 'Started an auction for "' + a.name + '" (' + copies + (copies === 1 ? ' copy' : ' copies') + ', from ' + minBid + ' Bolts)', a.creator);
      this.saveAsset(a);
      this.recordAuctionEvent(a, 'auction_started', me.name, minBid);
      return okay({ asset: this.publicAsset(a, me) });
    }
    if (name === 'auction.bid') {
      const a = this.assets.get(str(args, 'id'));
      if (!a || !a.auction) return fail('That item isn\'t up for auction.');
      if (!this.auctionOpen(a, t)) return fail('That auction is over.');
      if (me.owned.includes(a.id)) return fail('You already have ' + a.name + '.');
      const au = a.auction, amount = num(args, 'amount');
      const mine = au.bids.find((b) => b.by === me.id);
      const need = mine ? mine.amount + 1 : au.bids.length < au.copies ? au.minBid : au.bids[au.bids.length - 1].amount + 1;
      if (amount < need || amount > kAuctionMostBid) return fail(mine ? 'Bid more than your last bid (' + mine.amount + ' Bolts).' : 'Bid at least ' + need + ' Bolts.');
      const more = amount - (mine ? mine.amount : 0);   // (raising your bid only takes the difference)
      if (this.balance(me) < more) return fail('You need ' + (more - this.balance(me)) + ' more Bolts for that bid.');
      this.add(me, -more, (mine ? 'Raised your bid on ' : 'Bid on ') + a.name, 'bid:' + a.id + ':' + randomHex(4));
      if (mine) { mine.amount = amount; mine.at = t; } else au.bids.push({ by: me.id, amount, at: t });
      au.bids.sort((x, y) => y.amount - x.amount || x.at - y.at);   // highest first; a tie goes to whoever bid first
      while (au.bids.length > au.copies) {   // pushed off the list: their Bolts back
        const out = au.bids.pop(), u = this.users.get(out.by);
        if (!u) continue;
        this.add(u, out.amount, 'Outbid on ' + a.name + ' (your Bolts back)', 'outbid:' + a.id + ':' + randomHex(4));
        this.notify(u, 'auction', 'Someone outbid you on ' + a.name + '. Your ' + out.amount + ' Bolts are back. Bid again to get it!', a.id);
      }
      if (au.endsAt - t < kAuctionExtend) au.endsAt = t + kAuctionExtend;
      this.saveAsset(a);
      this.recordAuctionEvent(a, 'bid_placed', me.name, amount);
      return okay({ asset: this.publicAsset(a, me), me: this.meJson(me) });
    }
    if (name === 'auction.cancel') {
      if (!this.isStaff(me)) return fail('Only staff can cancel auctions.');
      const a = this.assets.get(str(args, 'id'));
      if (!a || !this.auctionOpen(a, t)) return fail('That item isn\'t up for auction.');
      for (const b of a.auction.bids) {
        const u = this.users.get(b.by);
        if (!u) continue;
        this.add(u, b.amount, 'Auction for ' + a.name + ' was cancelled (your Bolts back)', 'auctionback:' + a.id + ':' + randomHex(4));
        this.notify(u, 'auction', 'The auction for ' + a.name + ' was cancelled. Your ' + b.amount + ' Bolts are back.', a.id);
      }
      a.auction.bids = [];
      a.auction.done = true;
      a.auction.cancelled = true;
      this.staffDid(me, 'auction', 'Cancelled the auction for "' + a.name + '"', a.creator);
      this.saveAsset(a);
      this.recordAuctionEvent(a, 'auction_cancelled', me.name);
      return okay({ asset: this.publicAsset(a, me), me: this.meJson(me) });
    }
    if (name === 'resale.list') {
      // Put your copy of a limited up for sale (price 0 = take it off sale).
      const a = this.assets.get(str(args, 'id'));
      const c = a && a.limited && (a.copies || []).find((x) => x.serial === num(args, 'serial'));
      if (a && a.limited && limitedTypeOf(a) !== 'limited_u') return fail('This Limited is not resellable.');
      if (!c || c.owner !== me.id) return fail('You don\'t have that copy.');
      c.price = clamp(num(args, 'price'), 0, 10000000);
      this.saveAsset(a);
      return okay({ asset: this.publicAsset(a, me) });
    }
    if (name === 'resale.buy') {
      const a = this.assets.get(str(args, 'id'));
      const c = a && a.limited && (a.copies || []).find((x) => x.serial === num(args, 'serial'));
      if (a && a.limited && limitedTypeOf(a) !== 'limited_u') return fail('This Limited is not resellable.');
      if (!c || !(c.price > 0)) return fail('That copy isn\'t for sale (any more).');
      if (c.owner === me.id) return fail('That\'s your own copy.');
      if (this.balance(me) < c.price) return fail('You need ' + (c.price - this.balance(me)) + ' more Bolts for that.');
      const seller = this.users.get(c.owner);
      this.add(me, -c.price, 'Bought ' + a.name + ' #' + c.serial, 'resale:' + a.id + ':' + c.serial + ':' + randomHex(4));
      if (seller) {
        const share = Math.floor(c.price * kCreatorSharePercent / 100);
        this.add(seller, share, 'Sold ' + a.name + ' #' + c.serial, 'resold:' + a.id + ':' + c.serial + ':' + randomHex(4));
        this.notify(seller, 'sale', me.name + ' bought your ' + a.name + ' #' + c.serial + '. You got ' + share + ' Bolts.', a.id);
      }
      c.owner = me.id;
      c.price = 0;
      this.saveAsset(a);
      this.syncOwned(me, a);
      if (seller) this.syncOwned(seller, a);
      return okay({ me: this.meJson(me) });
    }
    // --- Trading limited copies ---
    if (name.startsWith('trade.')) this.expireTrades(t);
    if (name === 'trade.inventory') {
      const u = this.findPerson(args.user);
      if (!u) return fail('There\'s no account with that ID on this server.');
      // Someone who hid their inventory from you: you see nothing (and can't trade with them).
      const canSee = this.seesInventory(me, u);
      return okay({ user: this.publicUser(u), items: canSee ? this.copiesOf(u) : [], hidden: !canSee });
    }
    if (name === 'trade.send') {
      const to = this.findPerson(args.to);
      if (!to || to.userId === 0) return fail('There\'s no account with that ID on this server.');
      if (to.id === me.id) return fail('You can\'t trade with yourself.');
      if (this.blocks(me, to)) return fail('You can\'t trade with that account.');
      if (!this.seesInventory(me, to)) return fail(to.name + ' keeps their inventory private, so you can\'t trade with them.');
      const pick = (list) => (Array.isArray(list) ? list : []).slice(0, 4).map((x) => ({ id: String(x && x.id || ''), serial: Number(x && x.serial) | 0 }));
      const give = pick(args.give), get = pick(args.get);
      if (!give.length || !get.length) return fail('Pick at least one of your limiteds and one of theirs.');
      const holds = (u, list) => list.every((x) => { const a = this.assets.get(x.id); return a && a.limited && limitedTypeOf(a) === 'limited_u' && (a.copies || []).some((c) => c.serial === x.serial && c.owner === u.id); });
      if (!holds(me, give)) return fail('You don\'t have all of those.');
      if (!holds(to, get)) return fail('They don\'t have all of those.');
      if (this.trades.filter((x) => x.from === me.id && x.status === 'open').length >= 20) return fail('You have 20 trades waiting already.');
      const trade = { id: 'tr-' + randomHex(6), from: me.id, to: to.id, give, get, status: 'open', created: t, updated: t };
      this.trades.push(trade);
      this.dirty.trades = true;
      this.notify(to, 'trade', me.name + ' sent you a trade.', trade.id);
      return okay({ trade });
    }
    if (name === 'trade.list') {
      const named = (x) => {
        const f = this.users.get(x.from), to = this.users.get(x.to);
        const label = (l) => l.map((i) => { const a = this.assets.get(i.id); return Object.assign({ name: a ? a.name : '(gone)', kind: a ? a.kind : '' }, i); });
        return Object.assign({}, x, { fromName: f ? f.name : '?', toName: to ? to.name : '?', give: label(x.give), get: label(x.get) });
      };
      const mine = this.trades.filter((x) => x.from === me.id || x.to === me.id).slice(-100).reverse().map(named);
      return okay({ trades: mine, items: this.copiesOf(me) });
    }
    if (name === 'trade.accept' || name === 'trade.decline' || name === 'trade.cancel') {
      const tr = this.trades.find((x) => x.id === str(args, 'id'));
      if (!tr || tr.status !== 'open') return fail('That trade isn\'t open (any more).');
      if (name === 'trade.cancel' ? tr.from !== me.id : tr.to !== me.id) return fail('That isn\'t your trade to answer.');
      if (name !== 'trade.accept') {
        this.finishTrade(tr, name === 'trade.cancel' ? 'cancelled' : 'declined', t);
        if (name === 'trade.decline') this.notify(this.users.get(tr.from), 'trade', me.name + ' turned down your trade.', tr.id);
        return okay({ trade: tr });
      }
      const from = this.users.get(tr.from);
      const copy = (x) => { const a = this.assets.get(x.id); return a && a.limited ? (a.copies || []).find((c) => c.serial === x.serial) : null; };
      const ok = from && tr.give.every((x) => { const c = copy(x); return c && c.owner === from.id; }) &&
        tr.get.every((x) => { const c = copy(x); return c && c.owner === me.id; });
      if (!ok) { this.finishTrade(tr, 'failed', t); return fail('Someone doesn\'t have those items any more, so the trade can\'t happen.'); }
      const touched = new Set();
      for (const x of tr.give) { const c = copy(x); c.owner = me.id; c.price = 0; touched.add(x.id); }
      for (const x of tr.get) { const c = copy(x); c.owner = from.id; c.price = 0; touched.add(x.id); }
      for (const id of touched) { const a = this.assets.get(id); this.saveAsset(a); this.syncOwned(me, a); this.syncOwned(from, a); }
      this.finishTrade(tr, 'accepted', t);
      this.notify(from, 'trade', me.name + ' accepted your trade!', tr.id);
      return okay({ trade: tr, me: this.meJson(me) });
    }
    // Past trades: your finished trades, newest first, a page at a time. Only the two people
    // in a trade see it. `gave` and `got` are from your side.
    if (name === 'trade.history') {
      const n = [...this.sql.exec('SELECT COUNT(*) AS n FROM pasttrades WHERE a = ? OR b = ?', me.id, me.id)][0].n;
      const pages = Math.max(1, Math.ceil(n / kPastTradesPage));
      const page = Math.min(Math.max(1, Math.trunc(Number(args.page)) || 1), pages);
      const rows = [...this.sql.exec('SELECT data FROM pasttrades WHERE a = ? OR b = ? ORDER BY at DESC, rowid DESC LIMIT ? OFFSET ?',
        me.id, me.id, kPastTradesPage, (page - 1) * kPastTradesPage)];
      const trades = rows.map((r) => {
        const x = JSON.parse(r.data), sent = x.from === me.id, otherId = sent ? x.to : x.from, other = this.users.get(otherId);
        return { id: x.id, status: x.status, created: x.created, finished: x.finished, sent,
          with: { id: otherId, userId: other ? other.userId : 0, name: other ? other.name : (sent ? x.toName : x.fromName) },
          gave: sent ? x.give : x.get, got: sent ? x.get : x.give };
      });
      return okay({ trades, page, pages, total: n });
    }
    if (name === 'delete') {
      const a = this.assets.get(str(args, 'id'));
      if (!a) return fail('That doesn\'t exist (any more).');
      if (a.creator !== me.id && !this.isStaff(me)) return fail('You can only delete your own things.');
      if (a.limited && (a.copies || []).length && !this.isOfficial(me)) return fail('People own copies of this Limited, so it can\'t be deleted.');
      if (this.auctionOpen(a, t)) return fail('This item is up for auction. Cancel the auction first (that gives everyone their Bolts back).');
      if (a.creator !== me.id) this.staffDid(me, 'delete', 'Deleted ' + KIND_TITLE(a) + ' "' + a.name + '"', a.creator);
      this.sql.exec('DELETE FROM files WHERE id = ? OR id = ? OR id = ?', a.id, 'thumb:' + a.id, 'icon:' + a.id);
      for (const sh of a.shots || []) this.sql.exec('DELETE FROM files WHERE id = ?', 'shot:' + a.id + ':' + sh.id);
      for (const x of a.versions || []) this.sql.exec('DELETE FROM files WHERE id = ?', 'ver:' + a.id + ':' + x.v);   // its version history
      if (this.aiTrackedContent && this.aiTrackedContent.has(a.id)) {
        this.sql.exec('DELETE FROM ai_content_eligibility WHERE content_id = ?', a.id);
        this.sql.exec('DELETE FROM ai_dataset_screenings WHERE content_id = ?', a.id);
        this.sql.exec('INSERT INTO ai_training_audit (id, account_id, content_id, event_type, details, created_at) VALUES (?, ?, ?, ?, ?, ?)',
          randomHex(16), a.creator, a.id, 'content.deleted', JSON.stringify({ actorId: me.id }), now());
        this.aiTrackedContent.delete(a.id);
        this.aiEligibilityFingerprint.delete(a.id);
      }
      this.assets.delete(a.id);
      this.dirty.assets.add(a.id);
      this.unsearch(a.id);
      return okay();
    }
    if (name === 'creator.earnings') return this.earningsOp(name, me);   // earnings.js
    if (name === 'asset.view') return this.assetViewOp(me, args);   // creator-dashboard.js
    // Creator stats: everything you made, with totals and the last 30 days (plays, sales, Bolts earned).
    if (name === 'creator.stats') {
      if (me.userId === 0) return fail('Sign up first.');
      const t0 = now(), days = [];
      for (let i = 29; i >= 0; i--) days.push(utcDay(t0 - i * 86400));
      const mine = [...this.assets.values()].filter((a) => a.creator === me.id);
      const items = mine.map((a) => {
        const d = a.days || {};
        const series = (f) => days.map((k) => (d[k] && d[k][f]) || 0);
        const sum = (f) => Object.values(d).reduce((n, x) => n + (x[f] || 0), 0);
        return { id: a.id, num: a.num || 0, kind: a.kind, name: a.name, plays: a.plays || 0, sales: a.sales || 0, price: a.price || 0,
          favorites: a.favorites || 0, likes: a.likes || 0, dislikes: a.dislikes || 0, playing: a.kind === 'game' ? this.playingIn(a.id) : 0,
          plays30: series('plays'), sales30: series('sales'), bolts30: series('bolts'), bolts60: sum('bolts'), ...dashboardSeries(a, days) };
      }).sort((x, y) => (y.plays + y.sales) - (x.plays + x.sales));
      return okay({ days, items });
    }
    // When people play your games: by hour of the day, new or returning players, and plays a day
    // for 90 days. Read from Supabase after this answer (supabaseFollowUp). game: one of yours, or all.
    if (name === 'creator.playtimes') {
      if (me.userId === 0) return fail('Sign up first.');
      const one = str(args, 'game');
      const games = [...this.assets.values()].filter((a) => a.kind === 'game' && a.creator === me.id && (!one || a.id === one)).map((a) => a.id);
      if (one && !games.length) return fail('That isn\'t one of your games.');
      if (!games.length || !this.env.SUPABASE_URL || !this.env.SUPABASE_SECRET_KEY) return okay({ playtimes: null });
      return okay({ supabase: { playtimes: games.slice(0, 200) } });
    }
    if (name === 'stats') return okay({ users: this.users.size, assets: this.assets.size, name: this.name });
    return fail('The server doesn\'t know how to do "' + name + '". It might need updating.');
  }

  // account.signup's recovery key: { key } to keep, { problem } to refuse, or {} (an older app, allowed
  // until RECOVERY_KEY_REQUIRED is '1'). src/server/ServerAccounts.cpp signupRecoveryKey is the same.
  signupRecoveryKey(me, username, args) {
    const key = lower(str(args, 'recoveryKey')), proof = lower(str(args, 'recoveryProof'));
    if (!key && !proof) {
      if (this.env.RECOVERY_KEY_REQUIRED === '1' && !this.isOfficial(me))
        return { problem: 'Signing up needs a recovery key now. Update the app and try again.' };
      return {};
    }
    if (!isRecoveryPublicKey(key) || !isRecoverySignature(proof)
      || !recoveryProofOk(verify, { purpose: 'signup', account: me.id, device: me.id, username, key }, proof))
      return { problem: 'Your recovery key didn\'t check out. Go back a step and make a new one.' };
    return { key };
  }

  accountOp(name, me, args) {
    const username = cleanText(str(args, 'username'), 30);
    if (name === 'account.ackWarning') {   // "I understand" on a staff warning
      const w = (me.warnings || []).find((x) => x.id === str(args, 'id'));
      if (!w) return fail('That warning is gone.');
      w.seen = true;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.check') {
      let problem = usernameProblem(username, this.isOfficial(me));
      if (!problem && this.takenNames.has(lower(username)) && !(this.isOfficial(me) && lower(username) === 'guts'))
        problem = 'That username is taken.';
      return okay({ available: !problem, problem });
    }
    if (name === 'account.signup') {
      const salt = lower(str(args, 'salt')), auth = lower(str(args, 'auth')), blob = lower(str(args, 'key'));
      if (!isHex(salt, 32, 32) || !isHex(auth, 64, 64) || !isHex(blob, 208, 208))
        return fail('The sign-up form was missing something. Update the app and try again.');
      const official = this.isOfficial(me);
      if (me.userId > 0 && !(official && !me.keyBlob)) return fail('This device is already signed up as ' + me.username + '.');
      // The recovery key (website/app/recoverykey.js): the device proves it holds the key by signing a
      // message bound to this device and this username. Only the public half is kept. Apps too old to
      // make one still sign up, unless RECOVERY_KEY_REQUIRED is '1' (turn that on once every app can).
      const recovery = this.signupRecoveryKey(me, username, args);
      if (recovery.problem) return fail(recovery.problem);
      if (official) {
        if (lower(username) !== 'guts') return fail('The staff account\'s username is Guts.');
        me.name = me.username;
      } else {
        const problem = usernameProblem(username);
        if (problem) return fail(problem);
        if (this.takenNames.has(lower(username))) return fail('That username is taken. Try another one.');
        me.userId = this.nextUserId++;
        me.username = username;
        this.takenNames.add(lower(username));
        me.name = username;
        this.gutsFollows(me);
        this.markSignup(me);   // (for the come-back numbers on Staff > Numbers)
      }
      me.pwSalt = salt; me.pwHash = hashHex(auth); me.keyBlob = blob;
      if (recovery.key) { me.recoveryPublicKey = recovery.key; me.recoveryKeyAt = now(); }
      this.dirty.ids = true;
      if (!this.hasRef(me, 'welcome')) this.add(me, 100, 'Welcome to Guts&Bolts!', 'welcome');
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    // --- your email, password and two-step verification (signed in) ---
    const provePassword = () => me.keyBlob && isHex(str(args, 'auth'), 64, 64) && hashHex(lower(str(args, 'auth'))) === me.pwHash;
    // Changing or removing the email is how someone with a stolen device would lock the real owner
    // out (no email = no "forgot password"), so it always needs the password and, when the
    // authenticator app is on, a code from it too. ('' if that's fine, else what's wrong.)
    const proveOwner = () => {
      if (me.keyBlob && !provePassword()) return 'Type your password to change your email.';
      if (me.totpSecret) {
        const step = totpCheck(me.totpSecret, str(args, 'appCode'), now(), me.totpLast ?? -1);
        if (step < 0) return 'Type the newest 6-digit code from your authenticator app.';
        me.totpLast = step;
      }
      return '';
    };
    if (name === 'account.recoveryKey.set') {
      // Make (or replace) your recovery key, for players who signed up before recovery keys.
      // Needs the password (and the authenticator code, if it's on): someone holding just a
      // logged-in device can't swap in their own key. The old key stops working right away.
      if (me.userId === 0) return fail('Sign up first.');
      if (this.isOfficial(me)) return fail('The Guts account doesn\'t use a recovery key.');
      if (!me.keyBlob) return fail('Set a password first, then make a recovery key.');
      if (!provePassword()) return fail('Wrong password.');
      if (me.totpSecret) {
        const step = totpCheck(me.totpSecret, str(args, 'code'), now(), me.totpLast ?? -1);
        if (step < 0) return Object.assign(fail('Type the newest 6-digit code from your authenticator app.'), { needCode: true, app: true });
        me.totpLast = step;
      }
      const key = lower(str(args, 'recoveryKey'));
      if (!recoveryProofOk(verify, { purpose: 'rotate', account: me.id, key }, lower(str(args, 'recoveryProof'))))
        return fail('That recovery key didn\'t check out. Make a new one and try again.');
      const replaced = !!me.recoveryPublicKey;
      me.recoveryPublicKey = key; me.recoveryKeyAt = now();
      this.saveUser(me);
      this.notify(me, 'security', replaced ? 'You made a new recovery key. The old one doesn\'t work any more.' : 'You made a recovery key. Keep it somewhere safe.');
      if (me.emailVerified && me.email)
        this.outbox.push({ to: me.email, subject: 'Your Guts&Bolts recovery key changed',
          text: 'Hi ' + me.username + ',\n\n' + (replaced ? 'A new recovery key was made for your account, and the old one stopped working.'
            : 'A recovery key was made for your account.') + '\n\nIf this wasn\'t you, change your password now and make a new recovery key.\n\n- Guts&Bolts' });
      return okay({ me: this.meJson(me), replaced });
    }
    if (name === 'account.email') {
      if (me.userId === 0) return fail('Sign up first.');
      const email = lower(cleanText(str(args, 'email'), 254));
      if (!isEmail(email)) return fail('That doesn\'t look like an email address.');
      const notOwner = proveOwner();
      if (notOwner) return Object.assign(fail(notOwner), { needAppCode: !!me.totpSecret });
      const problem = this.mailCode(me, 'email', email, 'Your Guts&Bolts email code',
        'Type this code on the Guts&Bolts website to add this email to your account (' + me.username + '):');
      if (problem) return fail(problem);
      me.pendingEmail = email;
      this.saveUser(me);
      return okay({ me: this.meJson(me), sentTo: maskEmail(email) });
    }
    if (name === 'account.emailVerify') {
      if (me.userId === 0 || !me.pendingEmail) return fail('Add an email first.');
      const problem = this.checkCode(me, 'email', str(args, 'code'));
      if (problem) return fail(problem);
      me.email = me.pendingEmail; me.emailVerified = true; me.pendingEmail = '';
      this.giveVerifiedHat(me);
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.emailRemove') {
      if (me.userId === 0) return fail('Sign up first.');
      const notOwner = proveOwner();
      if (notOwner) return Object.assign(fail(notOwner), { needAppCode: !!me.totpSecret });
      me.email = ''; me.emailVerified = false; me.pendingEmail = ''; me.twoStep = false;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.twoStep') {
      if (me.userId === 0) return fail('Sign up first.');
      if (!provePassword()) return fail('Wrong password.');
      const on = !!args.on;
      if (on && !me.emailVerified) return fail('Add and confirm an email first: the codes go there.');
      me.twoStep = on;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    // Authenticator app: setup gives a secret (and an otpauth:// link for the QR code);
    // a code from the app turns it on. Then logging in needs a code from the app.
    if (name === 'account.privacy') {
      if (me.userId === 0) return fail('Sign up first.');
      const p = this.privacyOf(me);
      if (PRIVACY.includes(args.status)) p.status = args.status;
      if (PRIVACY.includes(args.join)) p.join = args.join;
      if (PRIVACY.includes(args.messages)) p.messages = args.messages;   // who can send you messages
      if (PRIVACY.includes(args.inventory)) p.inventory = args.inventory;   // who can see your inventory
      if (args.search === 'everyone' || args.search === 'nobody') p.search = args.search;   // profile on search engines (seo.js)
      me.privacy = p;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.authAppSetup') {
      if (me.userId === 0) return fail('Sign up first.');
      if (me.keyBlob && !provePassword()) return fail('Wrong password.');
      me.totpPending = base32(crypto.getRandomValues(new Uint8Array(20)));
      this.saveUser(me);
      const label = encodeURIComponent('Guts&Bolts:' + me.username);
      return okay({ secret: me.totpPending,
        uri: 'otpauth://totp/' + label + '?secret=' + me.totpPending + '&issuer=' + encodeURIComponent('Guts&Bolts') + '&digits=6&period=30' });
    }
    if (name === 'account.authAppEnable') {
      if (!me.totpPending) return fail('Start setting it up first.');
      const step = totpCheck(me.totpPending, str(args, 'code'), now());
      if (step < 0) return fail('That code isn\'t right. Check your phone\'s clock, and type the newest code.');
      me.totpSecret = me.totpPending; me.totpPending = ''; me.totpLast = step;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.authAppDisable') {
      if (!me.totpSecret) return okay({ me: this.meJson(me) });
      if (me.keyBlob && !provePassword()) return fail('Wrong password.');
      if (totpCheck(me.totpSecret, str(args, 'code'), now()) < 0) return fail('That code isn\'t right.');
      me.totpSecret = ''; me.totpLast = -1;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.joinDate') {
      // Guts only: set the account's join date (earlier than it really was, e.g. when
      // the project started). Everyone sees it on the profile.
      if (!this.isOfficial(me)) return fail('Only Guts can change a join date.');
      const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(str(args, 'date'));
      const when = m ? Math.floor(Date.UTC(+m[1], +m[2] - 1, +m[3], 12) / 1000) : NaN;
      if (!Number.isFinite(when) || when < Date.UTC(2000, 0, 1) / 1000 || when > now()) return fail('Pick a date in the past (like 2025-09-15).');
      me.created = when;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.rename') {
      // Change your username for 1000 Bolts. Old usernames stay reserved for you: nobody
      // else can take them, and you can switch back to one (for the same price).
      if (me.userId === 0) return fail('Sign up first.');
      if (this.isOfficial(me)) return fail('The staff account is always Guts.');
      const username = cleanText(str(args, 'username'), 20);
      const problem = usernameProblem(username);
      if (problem) return fail(problem);
      const want = lower(username);
      if (want === lower(me.username)) {
        if (username === me.username) return fail('That\'s already your username.');
      } else {
        const mine = (me.pastNames || []).some((p) => lower(p) === want);
        if (!mine && this.takenNames.has(want)) return fail('That username is taken (usernames are never reused).');
      }
      if (this.balance(me) < kRenameCost) return fail('Changing your username costs ' + kRenameCost + ' Bolts. You have ' + this.balance(me) + '.');
      const old = me.username;
      this.add(me, -kRenameCost, 'Username change: ' + old + ' to ' + username, 'rename:' + randomHex(6));
      me.pastNames = (me.pastNames || []).filter((p) => lower(p) !== want);
      if (lower(old) !== want && !me.pastNames.some((p) => lower(p) === lower(old))) me.pastNames.push(old);
      me.username = username;
      me.name = username;
      this.takenNames.add(want);
      this.dirty.ids = true;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }
    if (name === 'account.password') {
      // Change your password: the new locked key comes from this device (which has the key).
      if (me.userId === 0 || !me.keyBlob) return fail('Set a password in the app first.');
      if (!provePassword()) return fail('Your current password is wrong.');
      const salt = lower(str(args, 'salt')), auth = lower(str(args, 'newAuth')), blob = lower(str(args, 'key'));
      if (!isHex(salt, 32, 32) || !isHex(auth, 64, 64) || !isHex(blob, 208, 208)) return fail('Something was missing. Try again.');
      me.pwSalt = salt; me.pwHash = hashHex(auth); me.keyBlob = blob;
      this.saveUser(me);
      return okay({ me: this.meJson(me) });
    }

    if (name === 'account.delete') {
      // Delete your account and what's personal in it, after typing your password (see deleteAccount).
      if (me.userId === 0) return fail('Sign up first.');
      if (this.isOfficial(me)) return fail('The staff account can\'t be deleted.');
      if (!me.keyBlob) return fail('Set a password in the app first.');
      if (!provePassword()) return fail('Wrong password.');
      this.deleteAccount(me);
      return okay({ deleted: true });
    }

    const u = this.findUsername(username);
    // --- forgot password: a code by email, then a new password (and a new key) ---
    if (name === 'account.forgot') {
      const sent = okay({ message: 'If that account has an email, we sent it a code. Check your inbox (and spam).' });
      if (!u || !u.emailVerified || !u.email) return sent;
      if (this.isOfficial(u)) return fail('The Guts account can\'t be reset by email.');
      const problem = this.mailCode(u, 'reset', u.email, 'Reset your Guts&Bolts password',
        'Someone (hopefully you) asked to reset the password for ' + u.username + '. Type this code on the website:');
      return problem && problem.startsWith('Email isn') ? fail(problem) : sent;
    }
    if (name === 'account.reset') {
      // The code came by email, or staff OK'd a reset for a support ticket (then there's no code:
      // it only works on the device that sent the ticket, which signs this request, with `ticket`).
      const c = u && u.codes && u.codes.reset;
      if (!u || !c || (!u.emailVerified && !c.ticket)) return fail('That code isn\'t right.');
      if (this.isOfficial(u)) return fail('The Guts account can\'t be reset by email.');
      if (me.userId > 0) return fail('Log out first: this device is signed in as ' + me.username + '.');
      if (c.device && c.device !== me.id) return fail('That code only works on the device that sent the support ticket.');
      const ticket = c.ticket;
      if (now() > c.exp) return fail('That code has expired. Ask for a new one.');
      if (c.tries >= kCodeTries) return fail('Too many wrong codes. Ask for a new one.');
      // The authenticator app protects the account even from someone who got into its email: a reset needs a code from it too.
      if (u.totpSecret) {
        const appCode = str(args, 'appCode');
        if (!appCode) return Object.assign(fail('This account uses an authenticator app. Type the 6-digit code from it too.'), { needAppCode: true });
        const step = totpCheck(u.totpSecret, appCode, now(), u.totpLast ?? -1);
        if (step < 0) { c.tries++; this.saveUser(u); return Object.assign(fail('That authenticator code isn\'t right (or was already used). Try the newest one.'), { needAppCode: true }); }
        u.totpLast = step;
      }
      const byTicket = ticket && str(args, 'ticket') === ticket;   // (device-bound above)
      if (byTicket) { delete u.codes.reset; this.saveUser(u); }
      else {
        const problem = this.checkCode(u, 'reset', str(args, 'code'));
        if (problem) return fail(problem);
      }
      const salt = lower(str(args, 'salt')), auth = lower(str(args, 'auth')), blob = lower(str(args, 'key'));
      if (!isHex(salt, 32, 32) || !isHex(auth, 64, 64) || !isHex(blob, 208, 208)) return fail('Something was missing. Try again.');
      // This device's key takes over the account; every older key (and device) is logged out.
      for (const k of u.keys || []) this.aliases.delete(k);
      u.keys = [me.id];
      this.aliases.set(me.id, u.id);
      u.keyRevoked = true;
      u.pwSalt = salt; u.pwHash = hashHex(auth); u.keyBlob = blob;
      this.failedLogins.delete(lower(u.username));
      this.saveUser(u);
      const tk = ticket && this.tickets.find((x) => x.id === ticket);
      if (tk) { tk.resetUsed = true; tk.status = 'closed'; tk.closedAt = now(); this.dirty.tickets = true; }
      return okay({ me: this.meJson(u) });
    }
    // --- "recover my account" with a recovery key (works with no email at all) ---
    // Step 1 asks for a one-use challenge bound to the account and this device; step 2 signs it with
    // the recovery key and sets a new password. Like a password reset, this device's key takes over and
    // every other logged-in device is logged out (the account ID, username, Bolts and items all stay).
    // Staff can't do this for anyone: there is no way round the signature.
    if (name === 'account.recover.start') {
      if (me.userId > 0) return fail('Log out first: this device is signed in as ' + me.username + '.');
      if (!u || u.deleted) return fail('There\'s no account with that username.');
      if (this.isOfficial(u)) return fail('The Guts account can\'t be recovered this way.');
      if (!u.recoveryPublicKey) return fail('That account doesn\'t have a recovery key. If it has an email, use "Forgot password" instead.');
      const c = this.recoveryChallenges.issue(u.id, me.id, 'recover');
      return okay({ account: u.id, nonce: c.nonce, expires: c.expiresAt });
    }
    if (name === 'account.recover.finish') {
      const wrong = 'That recovery key didn\'t work. Check it and start again.';
      if (me.userId > 0) return fail('Log out first: this device is signed in as ' + me.username + '.');
      if (!u || u.deleted || !u.recoveryPublicKey || this.isOfficial(u)) return fail(wrong);
      const salt = lower(str(args, 'salt')), auth = lower(str(args, 'auth')), blob = lower(str(args, 'key'));
      if (!isHex(salt, 32, 32) || !isHex(auth, 64, 64) || !isHex(blob, 208, 208)) return fail('Something was missing. Try again.');
      // The challenge is used up whether the proof is right or not: no second tries on one challenge.
      const c = this.recoveryChallenges.take(lower(str(args, 'nonce')), u.id, me.id, 'recover');
      if (!c) return fail('That took too long (or was already used). Start again.');
      if (!recoveryProofOk(verify, { purpose: 'recover', account: u.id, device: me.id, key: u.recoveryPublicKey, nonce: c.nonce, expires: c.expiresAt },
        lower(str(args, 'proof')))) return fail(wrong);
      if (u.banned) return fail(banMessage(u));
      for (const k of u.keys || []) this.aliases.delete(k);
      u.keys = [me.id];
      this.aliases.set(me.id, u.id);
      u.keyRevoked = true;
      u.pwSalt = salt; u.pwHash = hashHex(auth); u.keyBlob = blob;
      if (u.codes) delete u.codes.reset;   // an old reset code can't be used after this
      this.failedLogins.delete(lower(u.username));
      u.recoveredAt = now();
      this.saveUser(u);
      this.notify(u, 'security', 'Your account was recovered with your recovery key. Every other device was logged out.');
      if (u.emailVerified && u.email)   // just to let them know: never needed to recover
        this.outbox.push({ to: u.email, subject: 'Your Guts&Bolts account was recovered',
          text: 'Hi ' + u.username + ',\n\nSomeone used your recovery key to get back into your account and set a new password. '
            + 'Every other device was logged out.\n\nIf this wasn\'t you, someone has your recovery key: contact support from the website.\n\n- Guts&Bolts' });
      return okay({ me: this.meJson(u) });
    }
    // An account made on a device that never set a password can't be logged into anywhere else yet.
    const noLogin = (acc) => (!acc ? 'There\'s no account with that username.'
      : 'That account hasn\'t set a password yet, so it only works on the device it was made on. On that device, open the '
        + 'Guts&Bolts Player, go to Avatar > Your account and press "Set a password". Then you can log in here.');
    if (name === 'account.salt') {
      if (!u || !u.keyBlob) return fail(noLogin(u));
      return okay({ salt: u.pwSalt });
    }
    if (name === 'account.login') {
      if (!u || !u.keyBlob) return fail(noLogin(u));
      if (u.banned) return fail(banMessage(u));
      const t = now(), key = lower(username);
      const fails = (this.failedLogins.get(key) || []).filter((x) => t - x <= kLockoutSeconds);
      this.failedLogins.set(key, fails);
      if (fails.length >= kMaxWrongPasswords) return fail('Too many wrong passwords. Wait 10 minutes and try again.');
      const auth = lower(str(args, 'auth'));
      if (!isHex(auth, 64, 64) || hashHex(auth) !== u.pwHash) { fails.push(t); return fail('Wrong password.'); }
      if (u.totpSecret) {   // authenticator app (checked first; it doesn't need email)
        const code = str(args, 'code');
        if (!code) return Object.assign(fail('Type the 6-digit code from your authenticator app.'), { needCode: true, app: true });
        const step = totpCheck(u.totpSecret, code, now(), u.totpLast ?? -1);
        if (step < 0) { fails.push(t); return Object.assign(fail('That code isn\'t right (or was already used). Try the newest one.'), { needCode: true, app: true }); }
        u.totpLast = step;
        this.saveUser(u);
      } else if (u.twoStep && u.emailVerified) {
        const code = str(args, 'code');
        if (!code) {
          const problem = this.mailCode(u, 'login', u.email, 'Your Guts&Bolts login code',
            'Someone (hopefully you) is logging in to ' + u.username + '. Type this code to finish:');
          if (problem && !problem.startsWith('We just sent')) return fail(problem);
          return Object.assign(fail('We emailed a code to ' + maskEmail(u.email) + '. Type it in to finish logging in.'), { needCode: true });
        }
        const problem = this.checkCode(u, 'login', code);
        if (problem) return Object.assign(fail(problem), { needCode: true });
      }
      this.failedLogins.delete(key);
      // The locked key is for the account's newest key (after a password reset, not the account ID itself).
      const keyAccount = u.keys && u.keys.length ? u.keys[0] : u.id;
      return okay({ account: u.id, keyAccount, key: u.keyBlob, username: u.username, name: u.name });
    }
    return fail('Unknown request.');
  }

  // Delete an account (account.delete; ServerAccounts.cpp has the same). What's personal goes:
  // password and key backup, email, two-step, avatar, About me, posts, outfits, messages,
  // friends and follows (on both sides), favourites, notifications and logged-in devices.
  // Games and items stay (so what people bought keeps working), made by "Deleted user".
  // Its username (and old ones) and user number stay reserved: never given to anyone else.
  // Limited copies it holds stay its own, but come off resale and can't be traded (nobody can
  // reach a deleted account), so they're out of circulation for good.
  deleteAccount(u) {
    const t = now(), number = u.userId;
    this.cancelStripeSubs(u, 'account deleted');   // no more charges for a membership nobody can use (club-pay.js)
    delete u.stripeCustomer;
    // Account deletion leaves published games/items online, but it revokes all Fyxa permissions
    // and rights attestations attached to that account before its personal account data is erased.
    // Conversation sessions and user-authored memories are personal account data and must not
    // survive account deletion. The memory audit is also removed; training-rights audit follows
    // the existing retention behavior below.
    this.forgetActive(u);   // their hashed active days (active.js)
    this.sql.exec('DELETE FROM ai_memories WHERE account_id = ?', u.id);
    this.sql.exec('DELETE FROM ai_sessions WHERE account_id = ?', u.id);
    this.sql.exec('DELETE FROM ai_memory_audit WHERE account_id = ?', u.id);
    this.sql.exec('DELETE FROM ai_learning_signals WHERE account_id = ?', u.id);
    this.sql.exec('DELETE FROM ai_dataset_screenings WHERE owner_id = ?', u.id);
    this.sql.exec(`INSERT OR REPLACE INTO ai_training_preferences
      (account_id, training_enabled, reference_enabled, policy_version, notice_version, consent_method, updated_at, effective_at)
      VALUES (?, 0, 0, ?, ?, 'account_deleted', ?, ?)`, u.id, FYXA_AI_POLICY_VERSION, FYXA_AI_NOTICE_VERSION, t, t);
    this.sql.exec(`UPDATE ai_content_eligibility SET training_choice = -1, reference_choice = -1,
      rights_attested = 0, rights_status = 'unverified', training_eligible = 0, reference_eligible = 0,
      training_exclusion_reason = 'account_deleted', reference_exclusion_reason = 'account_deleted', updated_at = ?
      WHERE owner_id = ?`, t, u.id);
    this.sql.exec('INSERT INTO ai_training_audit (id, account_id, content_id, event_type, details, created_at) VALUES (?, ?, ?, ?, ?, ?)',
      randomHex(16), u.id, null, 'account.deleted', JSON.stringify({ accountId: u.id }), t);
    for (const n of [u.username, ...(u.pastNames || [])]) if (n) this.takenNames.add(lower(n));
    this.dirty.ids = true;
    for (const v of this.users.values()) {
      if (v === u) continue;
      let changed = false;
      for (const k of ['friends', 'friendIn', 'friendOut', 'following', 'followers'])
        if (Array.isArray(v[k]) && v[k].includes(u.id)) { v[k] = v[k].filter((x) => x !== u.id); changed = true; }
      if (changed) this.saveUser(v);
    }
    for (const id of [...(u.favorites || []), ...(u.itemFavorites || [])]) {
      const a = this.assets.get(id);
      if (a && a.favorites > 0) { a.favorites--; this.saveAsset(a); }
    }
    for (const g of this.groups.values()) {   // groups they own stay (with "Deleted user" as the owner)
      if (g.owner !== u.id && g.members[u.id]) { delete g.members[u.id]; this.saveGroup(g); }
      if (Array.isArray(g.requests) && g.requests.includes(u.id)) { g.requests = g.requests.filter((x) => x !== u.id); this.saveGroup(g); }
    }
    const limited = [];
    for (const a of this.assets.values()) {
      if (!a.limited) continue;
      for (const c of a.copies || []) if (c.owner === u.id) { if (c.price) { c.price = 0; this.saveAsset(a); } if (!limited.includes(a.id)) limited.push(a.id); }
    }
    for (const x of this.trades)
      if (x.status === 'open' && (x.from === u.id || x.to === u.id)) { x.status = 'cancelled'; x.updated = t; this.dirty.trades = true; }
    for (const x of this.tickets)   // email addresses left on support tickets
      if ((x.from === u.id || x.about === u.id) && (x.contact || x.code)) { x.contact = ''; delete x.code; this.dirty.tickets = true; }
    for (const k of u.keys || []) this.aliases.delete(k);   // devices logged in after a password reset
    this.disconnectApps(u.id, '');   // connected apps (like Lyreto) lose their link, and the avatar picture goes
    // What's left: the ID (so its requests are refused), when it was made, and its Limited copies.
    const { id, created } = u;
    for (const k of Object.keys(u)) delete u[k];
    Object.assign(u, { id, name: kDeletedName, created, lastSeen: 0, ledger: [], grants: {}, owned: limited, uploadDay: '', uploadsToday: 0,
      playDay: '', playEarned: 0, lastPlay: 0, banned: false, friends: [], friendIn: [], friendOut: [], following: [], followers: [],
      username: '', userId: 0, pwSalt: '', pwHash: '', keyBlob: '', chats: [], partyInvites: [], deleted: t });
    this.saveUser(u);
    this.staffDid({ id: 'system' }, 'account', 'Account #' + number + ' was deleted by its owner');
  }
  friendOp(name, me, args) {
    const person = (u) => ({ id: u.id, userId: u.userId, username: u.username, name: u.name, verified: this.isVerified(u), club: this.clubOf(u) });
    if (name === 'friends.pin' || name === 'friends.recent') return this.closeFriendsOp(name, me, args);   // close-friends.js
    if (name === 'friends.list') {
      const friends = [];
      for (const id of me.friends) {
        const u = this.findUser(id);
        if (!u) continue;
        const pr = this.presence(me, u);
        // (their look too, so the friends row on Home can show them dressed: website/app/friendsrow.js)
        const f = Object.assign(person(u), { online: pr.online, dnd: pr.dnd || undefined, avatar: u.avatar || null, wearing: this.wornItems(u) });
        if (pr.playing) f.playing = pr.playing;
        friends.push(f);
      }
      return okay({ friends: this.sortPinnedFriends(me, friends), incoming: me.friendIn.map((id) => this.findUser(id)).filter(Boolean).map(person),
        outgoing: me.friendOut.map((id) => this.findUser(id)).filter(Boolean).map(person) });
    }
    const them = this.findPerson(args.user);
    if (!them || them.userId === 0) return fail('There\'s no account with that ID on this server.');
    const following = me.following || (me.following = []), followers = them.followers || (them.followers = []);
    // Where you stand with someone (the in-game player list asks before showing its menu).
    if (name === 'friends.relation') {
      const friendship = them.id === me.id ? 'self' : me.friends.includes(them.id) ? 'friends'
        : me.friendOut.includes(them.id) ? 'sent' : me.friendIn.includes(them.id) ? 'received' : 'none';
      return okay({ id: them.id, name: them.name, friendship, following: following.includes(them.id),
        followers: followers.length });
    }
    // Following: one way, no asking (like Roblox). You see what they're up to.
    if (name === 'follow.add' || name === 'follow.remove') {
      if (them.id === me.id) return fail('You can\'t follow yourself.');
      const i = following.indexOf(them.id), j = followers.indexOf(me.id);
      if (name === 'follow.add') {
        if (them.banned || this.blocks(me, them)) return fail('You can\'t follow that account.');
        if (i < 0 && following.length >= kMaxFollowing) return fail('You already follow ' + kMaxFollowing + ' people.');
        if (i < 0) following.push(them.id);
        if (j < 0) { followers.push(me.id); this.notify(them, 'follow', me.name + ' follows you now.', me.id); }
      } else {
        if (i >= 0) following.splice(i, 1);
        if (j >= 0) followers.splice(j, 1);
      }
      this.saveUser(me, them);
      return okay({ following: name === 'follow.add', followers: followers.length });
    }
    if (them.id === me.id) return fail('You can\'t be friends with yourself (but we like you).');
    const drop = (list, id) => { const i = list.indexOf(id); if (i >= 0) list.splice(i, 1); };
    const addTo = (list, id) => { if (!list.includes(id)) list.push(id); };
    const clearRequests = () => { drop(me.friendIn, them.id); drop(me.friendOut, them.id); drop(them.friendIn, me.id); drop(them.friendOut, me.id); };
    const becomeFriends = () => {
      if (me.friends.length >= kMaxFriends || them.friends.length >= kMaxFriends)
        return fail('One of you already has ' + kMaxFriends + ' friends.');
      clearRequests();
      addTo(me.friends, them.id); addTo(them.friends, me.id);
      this.saveUser(me, them);
      this.notify(them, 'friend', me.name + ' is your friend now.', me.id);
      return okay({ status: 'friends' });
    };
    if (name === 'friends.add') {
      if (me.friends.includes(them.id)) return okay({ status: 'friends' });
      if (me.friendIn.includes(them.id)) return becomeFriends();
      if (them.banned || this.blocks(me, them)) return fail('You can\'t add that account.');
      if (me.friendOut.length >= kMaxRequests) return fail('You have too many friend requests waiting. Cancel some first.');
      if (them.friendIn.length >= kMaxRequests) return fail(them.name + ' has too many friend requests waiting.');
      addTo(me.friendOut, them.id); addTo(them.friendIn, me.id);
      this.saveUser(me, them);
      this.notify(them, 'friendRequest', me.name + ' sent you a friend request.', me.id);
      return okay({ status: 'sent' });
    }
    if (name === 'friends.accept') {
      if (!me.friendIn.includes(them.id)) return fail('That friend request isn\'t there any more.');
      return becomeFriends();
    }
    if (name === 'friends.decline' || name === 'friends.cancel' || name === 'friends.remove') {
      clearRequests();
      if (name === 'friends.remove') { drop(me.friends, them.id); drop(them.friends, me.id); this.unpinFriend(me, them.id); this.unpinFriend(them, me.id); }
      this.saveUser(me, them);
      return okay({ status: 'none' });
    }
    return fail('Unknown request.');
  }

  // --- Blocking and reports (ServerSafety.cpp has the same) ---
  safetyOp(name, me, args) {
    if (me.userId === 0) return fail('Sign up first.');
    const today = utcDay(now());
    const blocked = me.blocked || (me.blocked = []);
    if (name === 'block.list') {
      return okay({ people: blocked.map((id) => this.users.get(id)).filter(Boolean).map((u) => this.publicUser(u)) });
    }
    if (name === 'block.add' || name === 'block.remove') {
      const them = this.findPerson(args.user);
      if (!them || them.userId === 0) return fail('There\'s no account with that ID on this server.');
      if (them.id === me.id) return fail('You can\'t block yourself.');
      if (name === 'block.remove') {
        me.blocked = blocked.filter((id) => id !== them.id);
        this.saveUser(me);
        return okay({ blocked: false });
      }
      if (this.isStaff(them)) return fail('You can\'t block Guts&Bolts staff. Report them instead if something\'s wrong.');
      if (!blocked.includes(them.id)) {
        if (blocked.length >= kMaxBlocked) return fail('You\'ve blocked ' + kMaxBlocked + ' people already. Unblock some first.');
        blocked.push(them.id);
      }
      // Blocking ends everything between you: friends, requests, follows, open trades, and their messages to you.
      const drop = (list, id) => { const i = (list || []).indexOf(id); if (i >= 0) list.splice(i, 1); };
      for (const [a, b] of [[me, them], [them, me]]) {
        drop(a.friends, b.id); drop(a.friendIn, b.id); drop(a.friendOut, b.id); drop(a.following, b.id); drop(a.followers, b.id);
      }
      me.inbox = (me.inbox || []).filter((m) => m.from !== them.id);
      for (const x of this.trades)
        if (x.status === 'open' && ((x.from === me.id && x.to === them.id) || (x.from === them.id && x.to === me.id))) {
          this.finishTrade(x, 'cancelled');
        }
      this.saveUser(me, them);
      return okay({ blocked: true, me: this.meJson(me) });
    }
    if (name === 'report.send') {
      // kind: user, game, item, message (one in your inbox) or group; id: which one.
      const kind = str(args, 'kind'), id = str(args, 'id');
      if (!REPORT_KINDS.includes(kind)) return fail('You can\'t report that.');
      const reason = str(args, 'reason');
      if (!BAN_REASONS[reason]) return fail('Pick what\'s wrong.');
      const note = cleanText(str(args, 'note'), 500, true);
      let target = '', about = '', copy = null;
      if (kind === 'user') {
        const u = this.findPerson(id);
        if (!u || u.userId === 0) return fail('There\'s no account with that ID on this server.');
        if (u.id === me.id) return fail('You can\'t report yourself.');
        target = u.id; about = u.id;
      } else if (kind === 'game' || kind === 'item') {
        const a = this.assets.get(id);
        if (!a || (kind === 'game') !== (a.kind === 'game')) return fail('That isn\'t there any more.');
        target = a.id; about = a.creator;
      } else if (kind === 'message') {
        const m = (me.inbox || []).find((x) => x.id === id);
        if (!m) return fail('That message isn\'t in your inbox any more.');
        // Staff see a copy: the sender can't delete it from here.
        target = m.id; about = m.from; copy = { subject: m.subject, body: m.body, at: m.at };
      } else if (kind === 'comment') {
        // id: "game:comment". Staff see a copy, in case it's deleted.
        const [gid, cid] = id.split(':');
        const a = this.assets.get(gid), c = a && (a.comments || []).find((x) => x.id === cid);
        if (!c) return fail('That comment isn\'t there any more.');
        if (c.by === me.id) return fail('You can\'t report yourself.');
        target = id; about = c.by; copy = { subject: 'Comment on ' + a.name, body: c.text, at: c.at };
      } else if (kind === 'forum') {
        // id: "thread:post". Staff see a copy, in case it's deleted.
        const [tid, pid] = id.split(':');
        const th = this.forum.get(tid), p = th && th.posts.find((x) => x.id === pid);
        if (!p) return fail('That post isn\'t there any more.');
        if (p.by === me.id) return fail('You can\'t report yourself.');
        target = id; about = p.by; copy = { subject: 'Forum: ' + th.title, body: p.text, at: p.at };
      } else if (kind === 'image' || kind === 'board') {
        const r = kind === 'image' ? this.imageReportTarget(id, me) : this.boardReportTarget(id, me);   // image.js, boards.js
        if (typeof r === 'string') return fail(r);
        target = r.target; about = r.about; copy = r.copy;
      } else if (kind === 'art' || kind === 'paste' || kind === 'course' || kind === 'video' || kind === 'stream' || kind === 'audio' || kind === 'calendar') {
        const r = kind === 'art' ? this.artReportTarget(id, me) : kind === 'audio' ? this.audioReportTarget(id, me) : kind === 'paste' ? this.pasteReportTarget(id, me)
          : kind === 'calendar' ? this.calendarReportTarget(id, me)   // calendar.js
          : kind === 'video' ? this.videoReportTarget(id, me) : kind === 'stream' ? this.streamReportTarget(id, me)
          : this.academyReportTarget(id, me);   // art.js, paste.js, videos.js, streams.js, academy.js
        if (typeof r === 'string') return fail(r);
        target = r.target; about = r.about; copy = r.copy;
      } else {
        const g = this.groups.get(id);
        if (!g) return fail('That group isn\'t there any more.');
        target = g.id; about = g.owner;
      }
      if (me.reportDay !== today) { me.reportDay = today; me.reportsToday = 0; }
      const again = this.reports.find((x) => x.status === 'open' && x.from === me.id && x.kind === kind && x.target === target);
      if (again) {   // reporting the same thing twice just updates it
        again.reason = reason; again.note = note || again.note; again.at = now();
      } else {
        if (me.reportsToday >= kReportsPerDay) return fail('That\'s ' + kReportsPerDay + ' reports today. Staff will look at them; try again tomorrow.');
        me.reportsToday = (me.reportsToday || 0) + 1;
        this.reports.push({ id: 'rp-' + randomHex(6), from: me.id, kind, target, about, reason, note, copy, at: now(), status: 'open' });
        this.saveUser(me);
      }
      this.dirty.reports = true;
      return okay();
    }
    return fail('Unknown request.');
  }
  // --- Ban appeals (ServerSafety.cpp has the same) ---
  // A banned account can send staff one short note asking to be unbanned (u.appeal). Staff see
  // it next to the reports and accept it (an unban, through setBan) or deny it with a note; the
  // answer shows on the ban screen. One open appeal per ban: a new one only after staff answer,
  // or when the ban changes (appeal.banAt is the bannedAt it was sent for).
  appealIsCurrent(u) { return !!u.appeal && !!u.banned && (u.appeal.banAt || 0) === (u.bannedAt || 0); }
  canAppeal(u) { return !!u.banned && !(this.appealIsCurrent(u) && u.appeal.status === 'open'); }
  // What the banned person sees about their appeal for this ban (null: none yet).
  myAppeal(u) {
    if (!this.appealIsCurrent(u)) return null;
    const a = u.appeal;
    return { text: a.text, at: a.at, status: a.status, note: a.note || '', answeredAt: a.answeredAt || 0 };
  }
  appealOp(name, me, args) {
    if (name !== 'appeal.send') return fail('Unknown request.');
    if (!me.banned) return fail('Your account isn\'t banned.');
    if (!this.canAppeal(me)) return fail('You already appealed this ban. Staff will answer it soon.');
    const text = say(str(args, 'text'), kAppealLength, true);
    if (text.length < 10) return fail('Tell staff a bit more (at least 10 letters) about why the ban should be lifted.');
    const t = now();
    me.appeal = { id: 'ap-' + randomHex(6), text, at: t, banAt: me.bannedAt || 0, status: 'open',
      ban: { reason: me.banReason || '', note: me.banNote || '', at: me.bannedAt || 0, until: me.bannedUntil || 0 } };
    this.saveUser(me);
    this.notify(this.users.get(this.official), 'appeal', me.name + ' appealed their ban: "' + text.slice(0, 80) + '"', me.id);
    return okay({ me: this.meJson(me) });
  }
  // Appeals for the Staff page. Open: oldest first (first come, first served); closed: newest answers first.
  appealsJson(status) {
    const who = (id) => { const u = id && this.users.get(id); return u ? this.publicUser(u) : null; };
    // Who banned them, from the staff log: the newest ban of them from before the appeal.
    const bannedBy = (u) => {
      for (let i = this.staffLog.length - 1; i >= 0; i--) {
        const x = this.staffLog[i];
        if (x.action === 'ban' && x.about === u.id && x.at <= u.appeal.at) return who(x.by);
      }
      return null;
    };
    let list = [...this.users.values()].filter((u) => u.appeal && (status === 'open'
      ? u.appeal.status === 'open' && this.appealIsCurrent(u) : u.appeal.status === 'accepted' || u.appeal.status === 'denied'));
    if (status === 'open') list = list.sort((x, y) => x.appeal.at - y.appeal.at || (x.appeal.id < y.appeal.id ? -1 : 1)).slice(0, 100);
    else list = list.sort((x, y) => y.appeal.answeredAt - x.appeal.answeredAt || (x.appeal.id < y.appeal.id ? -1 : 1)).slice(0, 100);
    return list.map((u) => {
      const a = u.appeal, b = a.ban || {};
      return { id: a.id, user: this.publicUser(u), text: a.text, at: a.at, status: a.status, note: a.note || '',
        answeredAt: a.answeredAt || 0, answeredBy: who(a.by),
        ban: { reason: b.reason || '', title: BAN_REASONS[b.reason] || 'Breaking the rules', note: b.note || '', at: b.at || 0,
          until: b.until || 0, by: bannedBy(u) } };
    });
  }
  // Staff answer an appeal: accept (unbans them; only the official account can unban) or deny, with a short note.
  answerAppeal(me, args) {
    const id = str(args, 'id');
    const u = id ? [...this.users.values()].find((x) => x.appeal && x.appeal.id === id) : null;
    if (!u) return fail('That appeal isn\'t there any more.');
    if (u.appeal.status !== 'open' || !this.appealIsCurrent(u)) return fail('That appeal was already answered, or the ban changed.');
    const accept = args.accept === true;
    if (accept && !this.isOfficial(me)) return fail('Only the official Guts account can do that.');
    const a = u.appeal, note = cleanText(str(args, 'note'), 200);
    a.status = accept ? 'accepted' : 'denied'; a.note = note; a.answeredAt = now(); a.by = me.id;
    this.staffDid(me, 'appeal', (accept ? 'Accepted ' : 'Denied ') + u.name + '\'s ban appeal' + (note ? ': "' + note + '"' : ''), u.id);
    if (accept) {
      this.setBan(me, u, false, {});
      this.notify(u, 'appeal', 'Staff accepted your appeal, so your account isn\'t banned any more.' + (note ? ' Staff said: "' + note + '"' : ''), '');
    }
    this.saveUser(u);
    return okay({ appeals: this.appealsJson('open') });
  }

  // --- Connected apps ("Log in with Guts&Bolts", see CONNECT_APPS; ServerConnect.cpp has the same) ---
  connectApp(args) {   // the app and return address asked for, if both are ones we know
    const id = str(args, 'client_id'), app = Object.hasOwn(CONNECT_APPS, id) ? CONNECT_APPS[id] : null;
    if (!app) return { bad: fail('That app isn\'t one Guts&Bolts knows.') };
    if (app.device) return { bad: fail(app.name + ' links with a code: press "Link" in ' + app.name + ' and it opens the right page.') };
    if (!app.redirects.includes(str(args, 'redirect_uri')))
      return { bad: fail(app.name + ' asked to send you back to an address Guts&Bolts doesn\'t know, so it won\'t.') };
    return { id, app };
  }
  liveToken(token) {   // the live token record for an access token, or null
    if (!token) return null;
    const hash = hashHex(token), t = now();
    return this.connect.tokens.find((x) => x.hash === hash && x.expires > t && Object.hasOwn(CONNECT_APPS, x.app)) || null;
  }
  liveTokens(account) {
    const t = now();
    return this.connect.tokens.filter((x) => x.account === account && x.expires > t);
  }
  // Take away apps' links to an account (one app, or every app with ''), and its avatar picture when none are left.
  disconnectApps(account, app) {
    this.connect.tokens = this.connect.tokens.filter((x) => x.account !== account || (app && x.app !== app));
    if (!this.liveTokens(account).length && this.connect.pictures[account]) {
      delete this.connect.pictures[account];
      this.sql.exec('DELETE FROM files WHERE id = ?', 'avatar:' + account);
    }
    this.dirty.connect = true;
  }
  // The avatar picture apps show: a square PNG the website draws from your avatar (it can't be drawn here).
  saveAvatarPicture(u, b64) {
    const data = b64ToBytes(b64), size = pngSize(data);
    if (!size || data.length > kMaxAvatarPicture || size[0] > kAvatarPictureSide || size[1] > kAvatarPictureSide)
      return 'That avatar picture is too big, or isn\'t a PNG.';
    this.writeFile('avatar:' + u.id, data);
    this.connect.pictures[u.id] = now();
    this.dirty.connect = true;
    return '';
  }
  connectsJson(u) {
    return this.liveTokens(u.id).filter((x) => CONNECT_APPS[x.app])
      .map((x) => ({ id: x.app, name: CONNECT_APPS[x.app].name, site: CONNECT_APPS[x.app].site, at: x.at, scopes: tokenScopes(x) }));
  }
  // Signed requests from the website: the Connect page, and Settings > Connected apps.
  connectOp(name, me, args) {
    const t = now();
    if (name === 'connect.device' || name === 'connect.deviceApprove') return this.connectDeviceOp(name, me, args);   // connect-device.js
    if (name === 'connect.app' || name === 'connect.approve') {
      const c = this.connectApp(args);
      if (c.bad) return c.bad;
      if (!this.connect.secrets[c.id]) return fail(c.app.name + ' isn\'t set up on Guts&Bolts yet. Staff need to make its secret first.');
      const sc = connectScopes(c.app, str(args, 'scope'));
      if (sc.bad) return fail(sc.bad);
      if (name === 'connect.app')
        return okay({ app: { id: c.id, name: c.app.name, site: c.app.site }, connected: this.liveTokens(me.id).some((x) => x.app === c.id),
          scopes: sc.scopes.map((id) => ({ id, text: CONNECT_SCOPES[id] })) });
      if (str(args, 'picture')) {
        const bad = this.saveAvatarPicture(me, str(args, 'picture'));
        if (bad) return fail(bad);
      }
      const code = randomHex(24);
      this.connect.codes = this.connect.codes.filter((x) => t - x.at < kConnectCodeLife && x.account !== me.id);
      this.connect.codes.push({ hash: hashHex(code), account: me.id, app: c.id, redirect: str(args, 'redirect_uri'), at: t, scopes: sc.scopes });
      this.dirty.connect = true;
      return okay({ code });
    }
    if (name === 'connect.list') return okay({ apps: this.connectsJson(me) });
    if (name === 'connect.remove') {
      this.disconnectApps(me.id, str(args, 'id'));
      return okay({ apps: this.connectsJson(me) });
    }
    if (name === 'connect.picture') {   // a new look: the website sends a new picture, if any app is connected
      if (!this.liveTokens(me.id).length) return okay({ saved: false });
      const bad = this.saveAvatarPicture(me, str(args, 'picture'));
      return bad ? fail(bad) : okay({ saved: true });
    }
    return fail('Unknown request.');
  }
  // Requests from an app's own server (not signed: the client secret or the access token proves who's asking).
  // Failures carry `oauth`, the error word OAuth apps expect (worker/index.js sends it on).
  connectOpen(name, args) {
    const t = now(), oauthFail = (word, why) => Object.assign(fail(why), { oauth: word });
    if (name === 'connect.deviceStart' || name === 'connect.videoStart' || (name === 'connect.token' && str(args, 'grant_type') === DEVICE_GRANT))
      return this.connectDeviceOpen(name, args);   // apps that link with a code (connect-device.js)
    if (name === 'connect.token') {
      if (str(args, 'grant_type') && str(args, 'grant_type') !== 'authorization_code')
        return oauthFail('unsupported_grant_type', 'Only grant_type=authorization_code is supported.');
      const id = str(args, 'client_id'), secret = this.connect.secrets[id];
      if (!Object.hasOwn(CONNECT_APPS, id) || !secret || hashHex(str(args, 'client_secret')) !== secret.hash)
        return oauthFail('invalid_client', 'Wrong client_id or client_secret.');
      const hash = hashHex(str(args, 'code'));
      const code = this.connect.codes.find((x) => x.hash === hash && x.app === id && t - x.at < kConnectCodeLife);
      this.connect.codes = this.connect.codes.filter((x) => x !== code && t - x.at < kConnectCodeLife);   // every code works once
      this.dirty.connect = true;
      if (!code) return oauthFail('invalid_grant', 'That code is wrong, used or too old (they last 5 minutes).');
      if (str(args, 'redirect_uri') && str(args, 'redirect_uri') !== code.redirect) return oauthFail('invalid_grant', 'redirect_uri doesn\'t match.');
      const u = this.users.get(code.account);
      if (!u || u.deleted || u.userId === 0) return oauthFail('invalid_grant', 'That account is gone.');
      const token = 'gbt_' + randomHex(32);
      this.connect.tokens = this.connect.tokens.filter((x) => x.expires > t && !(x.account === u.id && x.app === id));
      const scopes = tokenScopes(code);
      this.connect.tokens.push({ hash: hashHex(token), account: u.id, app: id, at: t, expires: t + kConnectTokenLife, scopes });
      return okay({ access_token: token, token_type: 'Bearer', expires_in: kConnectTokenLife, scope: scopes.join(' ') });
    }
    // An app hands back a token it doesn't want any more (RFC 7009: the answer is the same whether it was live or not).
    if (name === 'connect.revoke') {
      const id = str(args, 'client_id'), secret = this.connect.secrets[id];
      if (!Object.hasOwn(CONNECT_APPS, id) || !secret || hashHex(str(args, 'client_secret')) !== secret.hash)
        return oauthFail('invalid_client', 'Wrong client_id or client_secret.');
      const hash = hashHex(str(args, 'token')), before = this.connect.tokens.length;
      this.connect.tokens = this.connect.tokens.filter((x) => !(x.hash === hash && x.app === id));
      if (this.connect.tokens.length !== before) this.dirty.connect = true;
      return okay({});
    }
    // Whose a token is and what it may do (worker/mcp.js asks before anything else): never the account's key.
    if (name === 'connect.tokenInfo') {
      const tok = this.liveToken(str(args, 'token'));
      const u = tok ? this.users.get(tok.account) : null;
      if (!u || u.deleted || u.banned) return oauthFail('invalid_token', 'That access token is wrong, too old, or the person disconnected the app.');
      return okay({ user: { id: String(u.userId), username: u.username }, app: tok.app, scopes: tokenScopes(tok) });
    }
    if (name === 'connect.userinfo') {
      const hash = hashHex(str(args, 'token'));
      const tok = str(args, 'token') ? this.connect.tokens.find((x) => x.hash === hash && x.expires > t) : null;
      const u = tok ? this.users.get(tok.account) : null;
      if (!u || u.deleted) return oauthFail('invalid_token', 'That access token is wrong, too old, or the person disconnected the app.');
      const origin = /^https?:\/\/[a-z0-9.:-]+$/i.test(str(args, 'origin')) ? str(args, 'origin') : 'https://gutsandbolts.net';
      const pic = this.connect.pictures[u.id];
      return okay({ user: { id: String(u.userId), username: u.username, avatar: pic ? origin + '/avatar/' + u.userId + '.png?v=' + pic : null } });
    }
    if (name === 'connect.avatarPicture') {   // (worker/index.js serves /avatar/<user number>.png with it)
      const n = Number(str(args, 'id'));
      const u = Number.isInteger(n) ? this.findUserId(n) : null;
      const data = u && !u.deleted && this.connect.pictures[u.id] ? this.readFile('avatar:' + u.id) : null;
      return data ? okay({ data: bytesToB64(data) }) : fail('No picture.');
    }
    return fail('Unknown request.');
  }
  // The Staff page's Connected apps box (official account only): each app's secret is made here,
  // shown once, and only its hash is kept. A new secret replaces the old one straight away.
  connectAdmin(name, me, args) {
    if (!this.isOfficial(me)) return fail('Only the official Guts account can do that.');
    if (name === 'admin.connectSecret') {
      const id = str(args, 'id');
      if (!Object.hasOwn(CONNECT_APPS, id)) return fail('That app isn\'t one Guts&Bolts knows.');
      const secret = 'gbs_' + randomHex(32);
      this.connect.secrets[id] = { hash: hashHex(secret), at: now() };
      this.dirty.connect = true;
      this.staffDid(me, 'connect', 'Made a new client secret for ' + CONNECT_APPS[id].name);
      return okay({ secret, apps: this.connectAppsJson() });
    }
    return okay({ apps: this.connectAppsJson() });
  }
  connectAppsJson() {
    const t = now();
    return Object.entries(CONNECT_APPS).map(([id, app]) => ({ id, name: app.name, site: app.site, redirects: app.redirects,
      device: !!app.device, secretAt: (this.connect.secrets[id] || {}).at || 0, people: this.connect.tokens.filter((x) => x.app === id && x.expires > t).length }));
  }

  // --- Support tickets (ServerSupport.cpp has the same) ---
  // Anyone can ask staff for help, even without logging in (like "I forgot my password and
  // my account has no email"). A ticket belongs to the device that sent it: only that device
  // sees staff's answers, and a reset code staff make only works there.
  supportOp(name, me, args) {
    const t = now();
    if (name === 'support.send') {
      const topic = TICKET_TOPICS.includes(str(args, 'topic')) ? str(args, 'topic') : 'other';
      const message = cleanText(str(args, 'message'), kTicketLength, true).trim();
      const contact = lower(cleanText(str(args, 'contact'), 254)).trim();
      const username = cleanText(str(args, 'username'), 32).trim().replace(/^@/, '');
      if (message.length < 10) return fail('Tell staff a bit more (at least 10 letters), so they know how to help.');
      if (contact && !isEmail(contact)) return fail('That doesn\'t look like an email address. You can leave it empty.');
      let about = me.userId > 0 ? me : null;
      if (username || (topic === 'password' && !about)) {
        about = this.findUsername(username);
        if (!about || about.userId === 0) return fail('There\'s no account called "' + username + '". Check the spelling.');
        if (this.isOfficial(about)) return fail('The Guts account can\'t get help this way.');
      }
      const mine = this.tickets.filter((x) => x.from === me.id && x.status === 'open');
      if (mine.length >= kOpenTickets) return fail('You already have ' + kOpenTickets + ' open tickets. Wait for staff to answer those first.');
      if (this.tickets.filter((x) => x.from === me.id && t - x.at < 86400).length >= kTicketsPerDay)
        return fail('That\'s enough tickets for today. Try again tomorrow.');
      const tk = { id: 'tk-' + randomHex(6), from: me.id, topic, about: about ? about.id : '', contact, message, at: t, status: 'open', replies: [] };
      this.tickets.push(tk);
      this.dirty.tickets = true;
      this.notify(this.users.get(this.official), 'ticket', 'New support ticket' + (about ? ' about ' + about.name : '') + ': "' + message.slice(0, 80) + '"', tk.id);
      return okay({ ticket: this.ticketJson(tk, false) });
    }
    if (name === 'support.mine') {
      const list = this.tickets.filter((x) => x.from === me.id).slice(-20).reverse();
      return okay({ tickets: list.map((x) => this.ticketJson(x, false)) });
    }
    return fail('Unknown request.');
  }
  // A ticket as JSON. Staff see who sent it and their contact; the sender sees staff's
  // answers and, while it works, the reset code staff made for them.
  ticketJson(x, forStaff) {
    const who = (id) => { const u = id && this.users.get(id); return u ? this.publicUser(u) : null; };
    const r = { id: x.id, topic: x.topic, message: x.message, at: x.at, status: x.status, about: who(x.about),
      replies: (x.replies || []).map((y) => ({ text: y.text, at: y.at, by: forStaff ? who(y.by) : null })) };
    if (x.status === 'closed') r.closedAt = x.closedAt;
    const u = x.about && this.users.get(x.about);
    const c = u && u.codes && u.codes.reset;
    const codeWorks = !!(c && c.ticket === x.id && now() <= c.exp && c.tries < kCodeTries);
    if (forStaff) {
      const from = this.users.get(x.from);
      r.from = from && from.userId > 0 ? this.publicUser(from) : null;   // null: a guest (not logged in)
      r.contact = x.contact || '';
      r.resetSent = codeWorks;
      r.resetUsed = !!x.resetUsed;
      r.hasEmail = !!(u && u.emailVerified);
      r.resetBlocked = u ? this.ticketResetBlocked(u) : '';   // why staff can't OK a reset for it ('' = they can)
      if (x.status === 'closed') r.closedBy = who(x.closedBy);
    } else if (codeWorks) {
      r.resetReady = true;   // this device can pick a new password (account.reset with ticket: r.id)
      r.resetUsername = u.username;
      r.resetUntil = c.exp;
    }
    if (!forStaff && x.resetUsed) r.resetUsed = true;
    return r;
  }
  // Why staff can't OK a password reset from a ticket for this account ('' if they can). Accounts
  // with a safer way back must use it: staff can't check who someone is, so a ticket is only
  // for accounts that have nothing else (no email, no authenticator app, no recovery key).
  ticketResetBlocked(u) {
    if (this.isOfficial(u)) return 'The Guts account can\'t be reset this way.';
    if (u.totpSecret) return 'This account uses an authenticator app, so staff can\'t reset it. Only the owner can get back in.';
    if (u.recoveryPublicKey) return 'This account has a recovery key. The owner can use it to get back in; staff can\'t reset it.';
    if (u.emailVerified) return 'This account has a confirmed email. Tell them to use "Forgot password" on the login page instead.';
    return '';
  }
  // Open tickets oldest first (first come, first served); closed ones newest first.
  ticketsJson(status) {
    const list = this.tickets.filter((x) => x.status === status);
    return (status === 'open' ? list.slice(0, 100) : list.slice(-100).reverse()).map((x) => this.ticketJson(x, true));
  }
  // Staff answer a ticket: a reply (the sender sees it on the Support page, and gets an
  // email too if they left one), a reset code, or closing it.
  ticketAdminOp(name, me, args) {
    const tk = this.tickets.find((x) => x.id === str(args, 'id'));
    if (!tk) return fail('That ticket isn\'t there any more.');
    const about = tk.about && this.users.get(tk.about);
    const tellSender = (text) => {
      this.notify(this.users.get(tk.from), 'support', text, tk.id);
      if (tk.contact && this.canMail)
        this.outbox.push({ to: tk.contact, subject: 'Guts&Bolts staff answered your ticket',
          text: 'Hi,\n\n' + text + '\n\nOpen the Support page on the Guts&Bolts website (on the same device you sent the ticket from) '
            + 'to see it and answer.\n\n- Guts&Bolts', code: '' });
    };
    if (name === 'admin.replyTicket') {
      const text = cleanText(str(args, 'text'), kTicketLength, true).trim();
      if (!text) return fail('Type an answer first.');
      tk.replies = (tk.replies || []).concat([{ by: me.id, text, at: now() }]);
      if (tk.status === 'closed') { tk.status = 'open'; delete tk.closedBy; delete tk.closedAt; }
      tellSender('Staff answered your support ticket: "' + text + '"');
      this.staffDid(me, 'ticket', 'Answered a support ticket' + (about ? ' about ' + about.name : ''), about ? about.id : '');
    } else if (name === 'admin.ticketReset') {
      // Let the device that sent the ticket pick a new password for the account it's about. Only for
      // accounts with no safer way back (see ticketResetBlocked), and staff must write down why they
      // believe it's really the owner: that goes in the staff log. There's no code to leak: the
      // reset only works from the ticket's own device, for kResetHours.
      if (tk.topic !== 'password' || !about) return fail('Only "I forgot my password" tickets can get a reset.');
      if (tk.status === 'closed') return fail('That ticket is closed.');
      const blocked = this.ticketResetBlocked(about);
      if (blocked) return fail(blocked);
      const reason = cleanText(str(args, 'reason'), 300, true).trim();
      if (reason.length < 10) return fail('Write why you\'re sure this is the owner (at least 10 letters). It goes in the staff log.');
      about.codes = about.codes || {};
      about.codes.reset = { exp: now() + kResetHours * 3600, tries: 0, sent: now(), device: tk.from, ticket: tk.id };
      delete tk.resetUsed;
      this.saveUser(about);
      tellSender('Staff OK\'d a password reset for ' + about.username + '. Open the Support page in the same browser to pick a new password. It works for ' + kResetHours + ' hours.');
      this.staffDid(me, 'ticket', 'OK\'d a password reset for ' + about.name + ' (support ticket). Why: ' + reason, about.id);
    } else if (name === 'admin.closeTicket') {
      tk.status = 'closed'; tk.closedBy = me.id; tk.closedAt = now();
      this.staffDid(me, 'ticket', 'Closed a support ticket' + (about ? ' about ' + about.name : ''), about ? about.id : '');
    } else return fail('Unknown request.');
    this.dirty.tickets = true;
    return okay({ tickets: this.ticketsJson('open') });
  }

  // Close every open report about the same thing as r ("done" or "dismissed"), log it once,
  // and say how many closed. (ServerSafety.cpp closeReportsAbout is the same.)
  closeReportsAbout(me, r, outcome) {
    let n = 0;
    for (const x of this.reports)
      if (x.status === 'open' && x.kind === r.kind && x.target === r.target) {
        x.status = 'closed'; x.outcome = outcome; x.closedBy = me.id; x.closedAt = now(); n++;
      }
    this.staffDid(me, 'report', (outcome === 'dismissed' ? 'Dismissed' : 'Closed') + ' the reports about a ' + r.kind + ' (' + (BAN_REASONS[r.reason] || r.reason) + ')', r.about);
    this.dirty.reports = true;
    return n;
  }

  // Reports for the Staff page, with names filled in. Open: oldest first (first come, first served).
  reportsJson(status) {
    const who = (id) => { const u = this.users.get(id); return u ? this.publicUser(u) : { id, name: '?', userId: 0 }; };
    const list = this.reports.filter((x) => x.status === status);
    const shown = status === 'open' ? list.slice(0, 100) : list.slice(-100).reverse();
    return shown.map((x) => {
      const r = { id: x.id, kind: x.kind, target: x.target, reason: x.reason, note: x.note || '', at: x.at, status: x.status,
        from: who(x.from), about: x.about ? who(x.about) : null, copy: x.copy || null,
        reports: list.filter((y) => y.kind === x.kind && y.target === x.target).length };
      if (x.kind === 'game' || x.kind === 'item') { const a = this.assets.get(x.target); r.name = a ? a.name : '(deleted)'; r.assetKind = a ? a.kind : ''; }
      if (x.kind === 'group') { const g = this.groups.get(x.target); r.name = g ? g.name : '(deleted)'; }
      if (x.kind === 'comment') { const a = this.assets.get(x.target.split(':')[0]); r.name = a ? a.name : '(deleted)'; r.game = a ? a.id : ''; }
      if (x.kind === 'forum') { const th = this.forum.get(x.target.split(':')[0]); r.name = th ? th.title : '(deleted)'; r.thread = th ? th.id : ''; }
      if (x.kind === 'art') { r.name = this.artReportName(x.target); r.piece = x.target.split(':')[0]; }   // art.js
      if (x.kind === 'paste') r.name = this.pasteReportName(x.target);   // paste.js
      if (x.kind === 'calendar') r.name = this.calendarReportName(x.target);   // calendar.js
      if (x.kind === 'image') { r.name = this.imageReportName(x.target); r.image = x.target; }   // image.js
      if (x.kind === 'board') { r.name = this.boardReportName(x.target); r.board = x.target; }   // boards.js
      if (x.kind === 'audio') { r.name = this.audioReportName(x.target); r.track = x.target.split(':')[0]; }   // audio.js
      if (x.kind === 'video') { r.name = this.videoReportName(x.target); r.video = x.target.split(':')[0]; }   // videos.js
      if (x.kind === 'stream') { r.name = this.streamReportName(x.target); r.stream = x.target.split(':')[0]; }   // streams.js
      if (x.kind === 'course') r.name = this.academyReportName(x.target);   // academy.js
      if (x.status === 'closed') { r.outcome = x.outcome; r.closedBy = who(x.closedBy); r.closedAt = x.closedAt; }
      return r;
    });
  }

  // --- The forum: boards of threads, each a list of posts (oldest first). ---
  forumOp(name, me, args) {
    const t = now();
    const staff = this.isStaff(me);
    const who = (id) => { const u = this.users.get(id); return u ? { id: u.id, userId: u.userId, name: u.name, verified: this.isVerified(u), club: this.clubOf(u), staff: this.isStaff(u), partner: this.isPartner(u), avatar: u.avatar || null } : { id, userId: 0, name: '?' }; };   // (avatar: their round picture by forum posts)
    const hidden = (id) => { const u = this.users.get(id); return !!u && this.blocks(me, u); };
    const boardOf = (id) => FORUM_BOARDS.find((b) => b.id === id);
    const threadsIn = (board) => [...this.forum.values()].filter((th) => th.board === board)
      .sort((x, y) => (y.pinned ? 1 : 0) - (x.pinned ? 1 : 0) || y.last - x.last);
    const summary = (th) => ({ id: th.id, title: th.title, by: who(th.by), at: th.at, last: th.last, lastBy: who(th.lastBy),
      replies: th.posts.length - 1, views: th.views || 0, pinned: !!th.pinned, locked: !!th.locked,
      board: th.board, boardName: (boardOf(th.board) || { name: '?' }).name,
      score: forumScore(th), myVote: me.userId !== 0 ? ((th.votes || {})[me.id] || 0) : 0,
      preview: forumPreview(th.posts[0] && th.posts[0].text), image: forumImage(th.posts[0] && th.posts[0].text),
      reactions: reactionList(th.posts[0] && th.posts[0].reacts, me.id), hasPoll: !!th.poll });
    // One page of a thread (page -1 = the last page).
    const threadPage = (th, page) => {
      const pages = Math.max(1, Math.ceil(th.posts.length / kForumPage));
      const p = page < 0 ? pages - 1 : clamp(page, 0, pages - 1);
      const b = boardOf(th.board) || { name: '?' };
      const posts = th.posts.slice(p * kForumPage, (p + 1) * kForumPage).filter((x) => !hidden(x.by))
        .map((x) => ({ id: x.id, text: x.text, at: x.at, edited: x.edited || 0, by: who(x.by), first: x.id === th.posts[0].id,
          canDelete: me.userId !== 0 && (x.by === me.id || staff), reactions: reactionList(x.reacts, me.id) }));
      return okay({ thread: Object.assign(summary(th), { board: th.board, boardName: b.name, poll: pollJson(th.poll, me.userId !== 0 ? me.id : '', t) }), posts, page: p, pages,
        canReply: me.userId !== 0 && (!th.locked || staff), canModerate: staff, canReact: me.userId !== 0, reactions: [...REACTIONS, ...this.emojisOf(me)] });
    };
    if (name === 'forum.boards') {
      return okay({ boards: FORUM_BOARDS.map((b) => {
        const list = threadsIn(b.id);
        const newest = list.slice().sort((x, y) => y.last - x.last)[0];
        return { id: b.id, name: b.name, about: b.about, staffOnly: !!b.staffOnly, threads: list.length,
          posts: list.reduce((n, th) => n + th.posts.length, 0),
          last: newest ? { thread: newest.id, title: newest.title, by: who(newest.lastBy), at: newest.last } : null };
      }) });
    }
    if (name === 'forum.search') {
      const q = str(args, 'q').trim().slice(0, 100).toLocaleLowerCase();
      if (q.length < 2) return fail('Enter at least two characters to search.');
      const requestedBoard = str(args, 'board');
      const boardFilter = requestedBoard && requestedBoard !== 'all' ? boardOf(requestedBoard) : null;
      if (requestedBoard && requestedBoard !== 'all' && !boardFilter) return fail('That board doesn’t exist.');
      const all = [...this.forum.values()].filter((th) => (!boardFilter || th.board === boardFilter.id) && !hidden(th.by)).sort((x, y) => y.last - x.last);
      const matches = [];
      for (const th of all) {
        const titleMatch = th.title.toLocaleLowerCase().includes(q);
        let matchedPost = -1;
        if (!titleMatch) matchedPost = th.posts.findIndex((post) => {
          const author = this.users.get(post.by);
          return (!author || !this.blocks(me, author)) && String(post.text || '').toLocaleLowerCase().includes(q);
        });
        if (!titleMatch && matchedPost < 0) continue;
        const b = boardOf(th.board) || { name: '?' }, postIndex = matchedPost < 0 ? 0 : matchedPost;
        const text = titleMatch ? th.title : String(th.posts[matchedPost].text || ''), at = text.toLocaleLowerCase().indexOf(q);
        const start = Math.max(0, at - 65);
        const snippet = (start ? '…' : '') + text.slice(start, Math.min(text.length, at + q.length + 95)) + (start + 160 < text.length ? '…' : '');
        matches.push({ id: th.id, title: th.title, board: th.board, boardName: b.name, by: who(th.by), last: th.last,
          replies: th.posts.length - 1, match: titleMatch ? 'title' : 'post', snippet, postPage: Math.floor(postIndex / kForumPage) });
      }
      const pageSize = 20, pages = Math.max(1, Math.ceil(matches.length / pageSize)), page = clamp(num(args, 'page'), 0, pages - 1);
      return okay({ results: matches.slice(page * pageSize, (page + 1) * pageSize), total: matches.length, page, pages });
    }
    if (name === 'forum.list') {
      // board "all" = every board (the front page feed). sort: active (newest reply, the old
      // order), hot, new (newest thread) or top (most votes). Pinned threads stay on top in a board.
      const all = str(args, 'board') === 'all';
      const b = all ? { id: 'all', name: 'All boards', about: 'Every board in one feed.', staffOnly: false } : boardOf(str(args, 'board'));
      if (!b) return fail('That board doesn\'t exist.');
      const sort = ['hot', 'new', 'top', 'active'].includes(str(args, 'sort')) ? str(args, 'sort') : 'active';
      const key = { active: (th) => th.last, new: (th) => th.at, top: forumScore, hot: forumHot }[sort];
      const list = (all ? [...this.forum.values()] : threadsIn(b.id)).filter((th) => !hidden(th.by))
        .sort((x, y) => (all ? 0 : (y.pinned ? 1 : 0) - (x.pinned ? 1 : 0)) || key(y) - key(x) || y.last - x.last);
      const pages = Math.max(1, Math.ceil(list.length / kForumPage)), page = clamp(num(args, 'page'), 0, pages - 1);
      return okay({ board: { id: b.id, name: b.name, about: b.about, staffOnly: !!b.staffOnly }, sort,
        threads: list.slice(page * kForumPage, (page + 1) * kForumPage).map(summary), page, pages,
        canPost: !all && me.userId !== 0 && (!b.staffOnly || staff) });
    }
    if (name === 'forum.post') {
      if (me.userId === 0) return fail('Sign up to post on the forum.');
      const b = boardOf(str(args, 'board'));
      if (!b) return fail('That board doesn\'t exist.');
      if (b.staffOnly && !staff) return fail('Only Guts&Bolts staff post in ' + b.name + '.');
      const title = say(str(args, 'title'), kForumTitle), text = say(str(args, 'text'), kForumText, true);
      if (!title) return fail('Give your thread a title.');
      const asked = makePoll(args.poll, say, t);   // a poll on the thread (polls.js)
      if (asked.error) return fail(asked.error);
      if (!text && !asked.poll) return fail('Write something first.');
      const key = 'ft:' + me.id;
      if (t - (this.lastPost.get(key) || 0) < kThreadCooldown) return fail('Slow down a little - wait a minute between new threads.');
      this.lastPost.set(key, t);
      const th = { id: 'f' + randomHex(6), board: b.id, title, by: me.id, at: t, last: t, lastBy: me.id, views: 0,
        pinned: false, locked: false, posts: [{ id: randomHex(6), by: me.id, text, at: t }] };
      if (asked.poll) th.poll = asked.poll;
      this.forum.set(th.id, th);
      this.dirty.forum.add(th.id);
      this.recordForumActivity(th, b.name, 'thread_created', me.name);
      // A full board: the threads quiet the longest go (pinned ones stay).
      const all = threadsIn(b.id).filter((x) => !x.pinned);
      for (const old of all.slice(kMaxBoardThreads)) { this.forum.delete(old.id); this.dirty.forum.add(old.id); }
      this.notifyMentions(me, text, 'a forum post', 'forum/t/' + th.id);   // mentions.js
      return threadPage(th, 0);
    }
    const th = this.forum.get(str(args, 'thread'));
    if (!th) return fail('That thread isn\'t there any more.');
    if (name === 'forum.thread') {
      // (peek: a link card in a chat or post looking at it, which isn't a visit)
      if (me.userId !== 0 && me.id !== th.by && args.peek !== true) { th.views = (th.views || 0) + 1; this.dirty.forum.add(th.id); }
      return threadPage(th, num(args, 'page'));
    }
    if (name === 'forum.vote') {   // vote: 1 (up), -1 (down) or 0 (take it back). Answers the thread's card.
      if (me.userId === 0) return fail('Sign up to vote on the forum.');
      const v = num(args, 'vote');
      if (![1, -1, 0].includes(v)) return fail('Vote up, down, or take your vote back.');
      const starter = this.users.get(th.by);
      if (starter && (this.blocks(me, starter) || this.blocks(starter, me))) return fail('You can\'t vote on this thread.');
      th.votes = th.votes || {};
      if (v) th.votes[me.id] = v; else delete th.votes[me.id];
      this.dirty.forum.add(th.id);
      return okay({ thread: summary(th) });
    }
    if (name === 'forum.pollVote') {   // option: an answer's number (from 0), or -1 to take your vote back. Answers the poll.
      if (me.userId === 0) return fail('Sign up to vote in polls.');
      const starter = this.users.get(th.by);
      if (starter && (this.blocks(me, starter) || this.blocks(starter, me))) return fail('You can\'t vote in this poll.');
      const bad = pollVote(th.poll, me.id, typeof args.option === 'number' ? Math.trunc(args.option) : NaN, t);
      if (bad) return fail(bad);
      this.dirty.forum.add(th.id);
      return okay({ poll: pollJson(th.poll, me.id, t) });
    }
    if (name === 'forum.react') {   // emoji on one post, on or off. Answers that post's reactions.
      if (me.userId === 0) return fail('Sign up to react on the forum.');
      const p = th.posts.find((x) => x.id === str(args, 'post'));
      if (!p) return fail('That post is already gone.');
      const author = this.users.get(p.by);
      if (author && (this.blocks(me, author) || this.blocks(author, me))) return fail('You can\'t react to this post.');
      const bad = toggleReaction(p, str(args, 'emoji'), me.id, this.ownsCosmetic(me, str(args, 'emoji')));
      if (bad) return fail(bad);
      this.dirty.forum.add(th.id);
      return okay({ post: p.id, reactions: reactionList(p.reacts, me.id) });
    }
    if (name === 'forum.reply') {
      if (me.userId === 0) return fail('Sign up to post on the forum.');
      if (th.locked && !staff) return fail('This thread is locked, so nobody can reply.');
      if (th.posts.length >= kMaxForumPosts) return fail('This thread is full. Start a new one!');
      const starter = this.users.get(th.by);
      if (starter && this.blocks(me, starter)) return fail('You can\'t reply to this thread.');
      const text = say(str(args, 'text'), kForumText, true);
      if (!text) return fail('Write something first.');
      const key = 'fr:' + me.id;
      if (t - (this.lastPost.get(key) || 0) < kReplyCooldown) return fail('Slow down a little - wait a few seconds between posts.');
      this.lastPost.set(key, t);
      th.posts.push({ id: randomHex(6), by: me.id, text, at: t });
      th.last = t; th.lastBy = me.id;
      this.dirty.forum.add(th.id);
      this.recordForumActivity(th, (FORUM_BOARDS.find((board) => board.id === th.board) || {}).name, 'thread_reply', me.name);
      if (starter && starter.id !== me.id) this.notify(starter, 'forum', me.name + ' replied to "' + th.title.slice(0, 60) + '"', th.id);
      this.notifyMentions(me, text, 'a forum reply', 'forum/t/' + th.id, starter ? [starter.id] : []);   // mentions.js
      return threadPage(th, -1);
    }
    if (name === 'forum.delete') {
      const i = th.posts.findIndex((x) => x.id === str(args, 'post'));
      if (i < 0) return fail('That post is already gone.');
      const p = th.posts[i];
      if (p.by !== me.id && !staff) return fail('You can only delete your own posts.');
      if (p.by !== me.id) this.staffDid(me, 'forum', 'Deleted a forum post in "' + th.title + '": "' + p.text.slice(0, 80) + '"', p.by);
      if (i === 0) {   // the first post: the whole thread goes
        this.forum.delete(th.id);
        this.dirty.forum.add(th.id);
        return okay({ gone: true, board: th.board });
      }
      th.posts.splice(i, 1);
      const lastPost = th.posts[th.posts.length - 1];
      th.last = lastPost.at; th.lastBy = lastPost.by;
      this.dirty.forum.add(th.id);
      return threadPage(th, num(args, 'page'));
    }
    if (name === 'forum.mod') {   // staff: pin it to the top, or lock it (no more replies)
      if (!staff) return fail('Only staff can do that.');
      if ('pinned' in args) th.pinned = !!args.pinned;
      if ('locked' in args) th.locked = !!args.locked;
      this.staffDid(me, 'forum', (th.pinned ? 'Pinned' : 'Unpinned') + ' and ' + (th.locked ? 'locked' : 'unlocked') + ' the thread "' + th.title + '"', th.by);
      this.dirty.forum.add(th.id);
      return threadPage(th, num(args, 'page'));
    }
    return fail('Unknown request.');
  }

  groupOp(name, me, args) {
    const t = now();
    const userJson = (id) => { const u = this.users.get(id); return { id, name: u ? u.name : '?', verified: !!u && this.isVerified(u) }; };
    if (name === 'groups.list') {
      const q = lower(cleanText(str(args, 'query'), 64));
      const found = [...this.groups.values()].filter((g) => !q || lower(g.name).includes(q));
      found.sort((a, b) => {
        const ma = Object.keys(a.members).length, mb = Object.keys(b.members).length;
        return ma !== mb ? mb - ma : b.created - a.created;
      });
      return okay({ groups: found.slice(0, 60).map((g) => this.publicGroup(g)) });
    }
    if (name === 'groups.mine') {
      return okay({ groups: this.groupsOf(me.id).map((g) => {
        const r = this.rankIn(g, me.id);
        return Object.assign(this.publicGroup(g), { role: r.name, perms: r.id === 'Owner' ? GROUP_PERMS.slice() : r.perms, unread: this.channelUnread(g, me) });
      }) });
    }
    if (name === 'groups.create') {
      const title = say(str(args, 'name'), 40);
      if (title.length < 3) return fail('Group names need at least 3 letters.');
      if (nameIsReserved(title) && !this.isOfficial(me)) return fail('That name belongs to Guts&Bolts.');
      for (const g of this.groups.values()) if (lower(g.name) === lower(title)) return fail('There\'s already a group called that.');
      const owned = [...this.groups.values()].filter((g) => g.owner === me.id).length;
      if (owned >= kMaxOwned) return fail('You already own ' + kMaxOwned + ' groups.');
      if (this.groupsOf(me.id).length >= kMaxJoined) return fail('You\'re in too many groups. Leave one first.');
      const fee = this.isVerified(me) ? 0 : kGroupFee;
      if (this.balance(me) < fee) return fail('Making a group costs ' + fee + ' Bolts (free for Verified people).');
      const g = { id: 'g-' + randomHex(5), name: title, description: say(str(args, 'description'), 1000, true), owner: me.id,
        created: t, color: clamp(typeof args.color === 'number' ? Math.trunc(args.color) : 0x3a7bd5, 0, 0xffffff),
        open: args.open === undefined ? true : !!args.open, members: { [me.id]: 'Owner' }, requests: [],
        shout: { by: '', text: '', time: 0 }, wall: [] };
      this.groups.set(g.id, g);
      this.channelsJoined(g, me);   // (group-channels.js: nothing unread to start with)
      if (fee > 0) this.add(me, -fee, 'Made the group ' + title, 'group:' + g.id);
      this.saveGroup(g);
      return okay({ group: this.publicGroup(g), me: this.meJson(me) });
    }
    const g = this.groups.get(str(args, 'id'));
    if (!g) return fail('That group doesn\'t exist (any more).');
    const staff = this.isStaff(me);
    const myRank = this.rankIn(g, me.id);
    const myLevel = myRank ? myRank.level : 0;
    const can = (perm) => this.groupCan(g, me, perm);
    const isOwner = !!myRank && myRank.id === 'Owner';
    const dropReq = (id) => { const i = g.requests.indexOf(id); if (i >= 0) { g.requests.splice(i, 1); return true; } return false; };
    const rankJson = (r) => ({ id: r.id, name: r.name, level: r.level, perms: r.perms });

    if (name === 'groups.get') {
      const members = Object.keys(g.members).map((id) => [id, this.rankIn(g, id)]).sort((x, y) => y[1].level - x[1].level).slice(0, 500)
        .map(([id, r]) => Object.assign(userJson(id), { role: r.name, rank: r.id, level: r.level }));
      const shoutInfo = g.shout && g.shout.text ? Object.assign(userJson(g.shout.by), { text: g.shout.text, time: g.shout.time }) : {};
      const wall = g.wall.slice(-60).map((p) => Object.assign(userJson(p.by), { text: p.text, time: p.time },
        p.poll ? { poll: pollJson(p.poll, myRank ? me.id : '', t) } : {}));
      const games = [...this.assets.values()].filter((x) => x.kind === 'game' && x.group === g.id && this.canPlay(x, me))
        .sort((x, y) => (y.plays || 0) - (x.plays || 0)).slice(0, 50).map((x) => this.publicAsset(x, me));
      const r = Object.assign(okay({ group: this.publicGroup(g), myRole: myRank ? myRank.name : '', myRank: myRank ? rankJson(myRank) : null,
        ranks: this.ranksOf(g).slice().sort((x, y) => y.level - x.level).map(rankJson), requested: g.requests.includes(me.id),
        memberList: members, shoutInfo, wall, games, channelUnread: this.channelUnread(g, me) }), this.groupExtras(g));   // (news, rankCounts: group-pages.js)
      if (can('manage')) r.requests = g.requests.map(userJson);
      if (can('funds') || staff) {
        r.funds = this.groupFunds(g);
        r.ledger = (g.ledger || []).slice(-50).reverse().map((e) => ({ amount: e[0], reason: e[1], at: e[2] }));
      }
      return r;
    }
    if (name === 'groups.join') {
      if (myRank) return okay();
      if (this.groupsOf(me.id).length >= kMaxJoined) return fail('You\'re in too many groups. Leave one first.');
      if (!g.open) {
        if (!g.requests.includes(me.id)) {
          g.requests.push(me.id);
          this.notify(this.users.get(g.owner), 'group', me.name + ' wants to join ' + g.name + '.', g.id);
        }
        this.saveGroup(g);
        return okay({ requested: true });
      }
      g.members[me.id] = 'Member';
      this.channelsJoined(g, me);
      this.saveGroup(g);
      return okay();
    }
    if (name === 'groups.leave') {
      if (isOwner) return fail('Owners can\'t leave. Give the group to someone else first, or delete it.');
      delete g.members[me.id];
      dropReq(me.id);
      this.saveGroup(g);
      return okay();
    }
    if (name === 'groups.post') {
      if (!myRank) return fail('Join the group to post on its wall.');
      const text = say(str(args, 'text'), 300, true);
      const asked = makePoll(args.poll, say, t);   // a poll for the group's members (polls.js)
      if (asked.error) return fail(asked.error);
      if (!text && !asked.poll) return fail('Write something first.');
      if (t - (this.lastPost.get(me.id) || 0) < kPostCooldown) return fail('Slow down a little - wait a few seconds between posts.');
      this.lastPost.set(me.id, t);
      g.wall.push(asked.poll ? { by: me.id, text, time: t, poll: asked.poll } : { by: me.id, text, time: t });
      if (g.wall.length > kWallSize) g.wall.shift();
      this.saveGroup(g);
      return okay();
    }
    if (name === 'groups.pollVote') {   // {id, by, time, option}: vote in a poll on the wall (members only). Answers the poll.
      if (!myRank) return fail('Join the group to vote in its polls.');
      const post = g.wall.find((p) => p.time === num(args, 'time') && p.by === str(args, 'by'));
      if (!post || !post.poll) return fail('That poll is gone.');
      const bad = pollVote(post.poll, me.id, typeof args.option === 'number' ? Math.trunc(args.option) : NaN, t);
      if (bad) return fail(bad);
      this.saveGroup(g);
      return okay({ poll: pollJson(post.poll, me.id, t) });
    }
    if (name === 'groups.deletePost') {
      const time = num(args, 'time'), by = str(args, 'by');
      const i = g.wall.findIndex((p) => p.time === time && p.by === by);
      if (i < 0) return fail('That post is already gone.');
      if (g.wall[i].by !== me.id && !can('manage') && !staff) return fail('You can only delete your own posts.');
      g.wall.splice(i, 1);
      this.saveGroup(g);
      return okay();
    }
    if (name === 'groups.shout') {
      if (!can('shout')) return fail('Your rank can\'t shout in this group.');
      g.shout = { by: me.id, text: say(str(args, 'text'), 200), time: t };
      this.saveGroup(g);
      return okay();
    }
    if (name === 'groups.edit') {
      if (!can('manage')) return fail('Your rank can\'t change this group.');
      if ('description' in args) g.description = say(str(args, 'description'), 1000, true);
      if ('color' in args) g.color = clamp(num(args, 'color'), 0, 0xffffff);
      if ('lyreto' in args && !this.setLyreto('group', g, str(args, 'lyreto'))) return fail('That isn\'t a Lyreto link. Copy your server\'s invite link in Lyreto: it starts with https://lyreto.com/');
      if ('open' in args) {
        g.open = !!args.open;
        if (g.open) { for (const id of g.requests) if (!g.members[id]) g.members[id] = 'Member'; g.requests = []; }
      }
      this.saveGroup(g);
      return okay({ group: this.publicGroup(g) });
    }
    if (name === 'groups.request') {
      if (!can('manage')) return fail('Your rank can\'t let people in.');
      const who = lower(str(args, 'user'));
      if (!dropReq(who)) return fail('They\'re not waiting any more.');
      if (args.accept) {
        g.members[who] = 'Member';
        this.channelsJoined(g, this.users.get(who));
        this.notify(this.users.get(who), 'group', 'You\'re in ' + g.name + ' now!', g.id);
      }
      this.saveGroup(g);
      return okay();
    }
    if (name === 'groups.member') {
      const who = lower(str(args, 'user'));
      let action = str(args, 'action');
      const theirRank = this.rankIn(g, who);
      if (!theirRank) return fail('They\'re not in this group.');
      if (who === me.id) return fail('You can\'t do that to yourself.');
      if (theirRank.id === 'Owner' && action !== 'owner') return fail('Nobody can change the owner.');
      let rankId = str(args, 'rank');
      if (action === 'admin' || action === 'member') { rankId = action === 'admin' ? 'Admin' : 'Member'; action = 'rank'; }   // (older apps)
      if (action === 'kick') {
        if (!((can('manage') && theirRank.level < myLevel) || staff)) return fail('You can\'t remove them.');
        delete g.members[who];
      } else if (action === 'rank') {
        const r = this.ranksOf(g).find((x) => x.id === rankId);
        if (!r || r.id === 'Owner') return fail('Pick a rank.');
        if (!can('ranks') || theirRank.level >= myLevel || (r.level >= myLevel && !isOwner)) return fail('You can only change the rank of people below you, to a rank below yours.');
        g.members[who] = r.id;
      } else if (action === 'owner') {
        if (!isOwner) return fail('Only the owner can give the group away.');
        const next = this.ranksOf(g).filter((x) => x.id !== 'Owner').sort((x, y) => y.level - x.level)[0];
        g.members[who] = 'Owner'; g.members[me.id] = next ? next.id : 'Member'; g.owner = who;
      } else {
        return fail('Unknown member action.');
      }
      this.saveGroup(g);
      return okay();
    }
    // The owner makes and changes ranks: { rank: {id (empty = new), name, level, perms} }.
    if (name === 'groups.rank') {
      if (!isOwner) return fail('Only the owner can change the ranks.');
      const want = args.rank && typeof args.rank === 'object' ? args.rank : {};
      const ranks = this.ranksOf(g).map((r) => ({ ...r, perms: r.perms.slice() }));
      const title = say(typeof want.name === 'string' ? want.name : '', 24);
      if (!title) return fail('Give the rank a name.');
      const perms = (Array.isArray(want.perms) ? want.perms : []).filter((x) => GROUP_PERMS.includes(x));
      let r = ranks.find((x) => x.id === want.id);
      if (!r) {
        if (ranks.length >= kMaxRanks) return fail('A group can have up to ' + kMaxRanks + ' ranks.');
        r = { id: 'r-' + randomHex(4) };
        ranks.push(r);
      }
      if (ranks.some((x) => x !== r && lower(x.name) === lower(title))) return fail('There\'s already a rank called that.');
      r.name = title;
      if (r.id === 'Owner') { r.level = 255; r.perms = GROUP_PERMS.slice(); }
      else {
        r.perms = [...new Set(perms)];
        r.level = r.id === 'Member' ? 1 : Number.isInteger(want.level) ? want.level : 0;
        if (r.id !== 'Member' && (r.level < 2 || r.level > 254)) return fail('Rank levels go from 2 to 254 (higher is more in charge).');
        if (ranks.some((x) => x !== r && x.level === r.level)) return fail('Another rank already has level ' + r.level + '.');
      }
      g.ranks = ranks;
      this.saveGroup(g);
      return okay();
    }
    if (name === 'groups.rankDelete') {
      if (!isOwner) return fail('Only the owner can change the ranks.');
      const id = str(args, 'rank');
      if (id === 'Owner' || id === 'Member') return fail('The Owner and Member ranks can\'t be deleted.');
      const ranks = this.ranksOf(g);
      if (!ranks.some((x) => x.id === id)) return fail('That rank is already gone.');
      g.ranks = ranks.filter((x) => x.id !== id);
      for (const [uid, rid] of Object.entries(g.members)) if (rid === id) g.members[uid] = 'Member';
      this.saveGroup(g);
      return okay();
    }
    // Pay a member from the group's Bolts.
    if (name === 'groups.payout') {
      if (!can('funds')) return fail('Your rank can\'t spend the group\'s Bolts.');
      const who = this.users.get(lower(str(args, 'user')));
      if (!who || !g.members[who.id]) return fail('You can only pay people in the group.');
      const amount = num(args, 'amount');
      if (!Number.isInteger(amount) || amount < 1) return fail('Pay at least 1 Bolt.');
      if (amount > this.groupFunds(g)) return fail('The group only has ' + this.groupFunds(g) + ' Bolts.');
      const ref = 'payout:' + g.id + ':' + randomHex(4);
      this.groupAdd(g, -amount, 'Paid ' + who.name + ' (by ' + me.name + ')', ref);
      this.add(who, amount, 'Payout from ' + g.name, ref);
      this.notify(who, 'group', g.name + ' paid you ' + amount + ' Bolts!', g.id);
      return okay({ funds: this.groupFunds(g) });
    }
    if (name === 'groups.removeGame') {   // the owner (or whoever adds games) takes a game out of the group
      const a = this.assets.get(str(args, 'game'));
      if (!a || a.group !== g.id) return fail('That game isn\'t in this group.');
      if (!isOwner && !(can('games') && a.creator === me.id) && !staff) return fail('Only the owner can take other people\'s games out.');
      a.group = '';
      this.saveAsset(a);
      return okay();
    }
    if (name === 'groups.delete') {
      if (!isOwner && !staff) return fail('Only the owner can delete the group.');
      for (const a of this.assets.values()) if (a.group === g.id) { a.group = ''; this.saveAsset(a); }
      this.groups.delete(g.id);
      this.dirty.groups.add(g.id);
      this.channelsDropGroup(g.id);   // its channels' messages (group-channels.js)
      return okay();
    }
    if (GROUP_PAGE_OPS.has(name)) return this.groupPageOp(name, me, args, g);   // group-pages.js
    if (CHANNEL_OPS.has(name)) return this.channelOp(name, me, args, g);   // group-channels.js
    return fail('The server doesn\'t know how to do "' + name + '". It might need updating.');
  }

  // --- the relay (ServerRelay.cpp) ---
  // People in a server: its players, plus the host when the host is a player (not a game server machine).
  headcount(s) { return s.players.size + (s.dedicated ? 0 : 1); }
  sessionJson(s) {
    const h = this.users.get(s.host);
    // Who's in it (the first few, with their avatars), for the Roblox-style server cards.
    const ids = s.dedicated ? [] : [s.host];
    for (const p of s.players) { const c = this.conns.get(p); if (c && c.account) ids.push(c.account); }
    const people = ids.slice(0, 5).map((id) => {
      const u = this.users.get(id);
      return { id, name: u ? u.name : '?', avatar: (u && u.avatar) || null };
    });
    return { id: s.id, game: s.game, title: s.title, players: this.headcount(s), max: s.max, private: s.priv,
      hostName: s.dedicated ? 'Guts&Bolts' : h ? h.name : '?', hostVerified: s.dedicated || (!!h && this.isVerified(h)),
      dedicated: !!s.dedicated, people };
  }
  // Whose server it is: private servers go by their owner's friends.
  ownerOf(s) { return s.owner || s.host; }
  // A private server code nobody's using (or waiting for).
  freeCode() {
    const used = (code) => [...this.sessions.values()].some((x) => x.code === code) ||
      [...this.pools.values()].some((p) => p.starting.has('code:' + code));
    let code;
    do code = makeCode(); while (used(code));
    return code;
  }
  sessionOf(userId) {
    for (const s of this.sessions.values()) {
      if (s.host === userId && !s.dedicated) return s;
      for (const p of s.players) { const c = this.conns.get(p); if (c && c.account === userId) return s; }
    }
    return null;
  }
  // The update log (the website's Updates page): built-in ones (updates.js) and ones staff posted.
  updateOp(name, me, args) {
    const t = now();
    if (name === 'updates.list') {
      // Newest first. A date in the future (a typo) counts as now, so it can't sit on top for ever.
      const when = (u) => Math.min(u.time, t);
      const all = [...this.posted, ...BUILT_IN_UPDATES].map((u) => ({ ...u, time: when(u) })).sort((a, b) => b.time - a.time);
      const limit = clamp(Number.isInteger(args.limit) ? args.limit : 50, 1, 100);
      return okay({ updates: all.slice(0, limit), latest: all.length ? all[0].id : '' });
    }
    if (name === 'updates.post') {
      if (!this.isStaff(me)) return fail('Only staff can post updates.');
      const title = cleanText(str(args, 'name'), 40);
      if (!title) return fail('Give the update a name.');
      const summary = cleanText(str(args, 'summary'), 200);
      const items = (Array.isArray(args.items) ? args.items : []).filter((x) => typeof x === 'string')
        .map((x) => cleanText(x, 160)).filter(Boolean).slice(0, 20);
      if (!summary && !items.length) return fail('Say what changed.');
      const tag = UPDATE_TAGS.includes(str(args, 'tag')) ? str(args, 'tag') : 'Engine';
      const u = { id: 'u-' + randomHex(6), name: title, version: cleanText(str(args, 'version'), 12), time: t, tag,
        summary, items, by: me.username || me.name };
      this.posted.unshift(u);
      this.posted = this.posted.slice(0, 300);
      this.dirty.updates = true;
      return okay({ update: u });
    }
    if (name === 'updates.delete') {
      if (!this.isStaff(me)) return fail('Only staff can delete updates.');
      const id = str(args, 'id');
      if (!this.posted.some((u) => u.id === id)) return fail('That update is built in (or already gone).');
      this.posted = this.posted.filter((u) => u.id !== id);
      this.dirty.updates = true;
      return okay({});
    }
    return fail('The server doesn\'t know how to do "' + name + '". It might need updating.');
  }

  serverOp(name, me, args) {
    const game = this.assets.resolve(cleanText(typeof args.game === 'string' ? args.game : '', 80));   // (its number works too)
    const asset = this.assets.get(game);
    const t = now();
    if (asset && !this.canPlay(asset, me)) return fail(this.noPlay(asset));
    const banned = name !== 'servers.list' && this.banMessageFor(asset, me);   // on one of the game's ban lists (banlists.js)
    if (banned) return fail(banned);
    if (name === 'servers.play') {
      let best = null;
      for (const s of this.sessions.values()) {
        if (s.priv || s.game !== game || (s.host === me.id && !s.dedicated) || this.headcount(s) + 1 > s.max) continue;
        if (!best || s.players.size > best.players.size) best = s;
      }
      if (best) return okay({ join: best.id });
      // Nobody's playing: a game server machine starts it if one is free, so the game
      // keeps going whoever leaves. (Players ask again shortly: "wait".) Otherwise you host it.
      if (asset && asset.kind === 'game' && args.dedicated !== false && this.startOnPool(asset)) return okay({ wait: 2 });
      return okay({ host: true });
    }
    // Your own private server. Like servers.play, a game server machine runs it if one is free
    // ("wait", then ask again with the code), so it stays up whoever leaves, you included.
    // Otherwise you host it yourself ("host").
    if (name === 'servers.private') {
      if (!asset || asset.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      const blocked = this.privateBlocked(me, game);
      if (blocked) return fail(blocked);
      const code = upper(cleanText(typeof args.code === 'string' ? args.code : '', 12));
      if (code) {
        for (const s of this.sessions.values()) if (s.code === code) return okay({ join: s.id, code });
        for (const pool of this.pools.values()) {
          const when = pool.starting.get('code:' + code);
          if (when && t - when <= kPoolStartWait) return okay({ wait: 2, code });
        }
        return okay({ host: true });   // the machine didn't start it: host it yourself
      }
      if (args.dedicated !== false) {
        const fresh = this.freeCode();
        if (this.startOnPool(asset, { priv: true, code: fresh, owner: me.id })) return okay({ wait: 2, code: fresh });
      }
      return okay({ host: true });
    }
    if (name === 'servers.list') {
      const list = [];
      for (const s of this.sessions.values()) {
        if (game && s.game !== game) continue;
        const friendHost = me.friends.includes(this.ownerOf(s));
        if (s.priv && !friendHost && this.ownerOf(s) !== me.id) continue;
        let friends = friendHost ? 1 : 0;
        for (const p of s.players) { const c = this.conns.get(p); if (c && me.friends.includes(c.account)) friends++; }
        list.push(Object.assign(this.sessionJson(s), { friends }));
        if (list.length >= 100) break;
      }
      const r = okay({ servers: list });
      if (asset && asset.kind === 'game') {
        r.privatePrice = asset.privatePrice || 0;
        r.privateUntil = this.privateUntil(me, game);
        r.privateNeedsBuy = !!this.privateBlocked(me, game);
      }
      return r;
    }
    // Buy (or add 30 days to) your own private server of a game.
    if (name === 'servers.buyPrivate') {
      if (me.userId === 0) return fail('Sign up to buy things.');
      if (!asset || asset.kind !== 'game') return fail('That game doesn\'t exist (any more).');
      const price = asset.privatePrice || 0;
      if (price <= 0) return fail('Private servers of this game are free.');
      if (asset.creator === me.id) return fail('Your own game\'s private servers are free for you.');
      if (this.balance(me) < price) return fail('You need ' + (price - this.balance(me)) + ' more Bolts for that.');
      const ref = 'private:' + game + ':' + randomHex(4);
      this.add(me, -price, 'Private server: ' + asset.name, ref);
      this.paySeller(asset, me, price, ref);   // to the group, or the creator
      me.privateServers = me.privateServers || {};
      me.privateServers[game] = Math.max(t, this.privateUntil(me, game)) + kPrivateDays * 86400;
      this.saveUser(me);
      return okay({ until: me.privateServers[game], me: this.meJson(me) });
    }
    return fail('Unknown request.');
  }

  // DataStores: what games save between visits (coins, levels...), kept here so every server
  // of a game sees the same data. Only servers we trust can read and write it: game server
  // machines (staff), staff, and the game's creator. Games other people host save on their
  // own computer instead (ScriptEngine falls back), so nobody can hand out free coins.
  dataOp(name, me, args) {
    const game = this.assets.resolve(cleanText(typeof args.game === 'string' ? args.game : '', 80));
    const asset = this.assets.get(game);
    if (!asset || asset.kind !== 'game') return fail('That game isn\'t there.');
    const trusted = this.isStaff(me) || asset.creator === me.id;
    if (name === 'data.can') return okay({ save: trusted });
    if (!trusted) return fail('Only the game\'s own servers can use its saved data.');
    // OrderedDataStore:GetSortedAsync: the numbers saved in one store, biggest (or smallest) first.
    //   data.sorted {game, store, ascending, limit (1-101: a page and one more), offset, min, max} -> {entries: [{key, value}]}
    if (name === 'data.sorted') {
      const store = typeof args.store === 'string' ? args.store : '';
      if (!store || store.length > kDataName) return fail('DataStore names are 1-' + kDataName + ' letters.');
      const limit = 'limit' in args ? clamp(num(args, 'limit'), 1, 101) : 50, offset = clamp(num(args, 'offset'), 0, 100000);
      const where = ['game = ?', 'store = ?', 'json_valid(value)', "json_type(value) IN ('integer', 'real')"], bind = [game, store];
      if (typeof args.min === 'number' && Number.isFinite(args.min)) { where.push('CAST(value AS REAL) >= ?'); bind.push(args.min); }
      if (typeof args.max === 'number' && Number.isFinite(args.max)) { where.push('CAST(value AS REAL) <= ?'); bind.push(args.max); }
      const order = args.ascending === true ? 'ASC' : 'DESC';
      const rows = [...this.sql.exec('SELECT key, value FROM gamedata WHERE ' + where.join(' AND ') +
        ' ORDER BY CAST(value AS REAL) ' + order + ', key LIMIT ? OFFSET ?', ...bind, limit, offset)];
      return okay({ entries: rows.map((row) => ({ key: row.key, value: JSON.parse(row.value) })) });
    }
    const store = typeof args.store === 'string' ? args.store : '', key = typeof args.key === 'string' ? args.key : '';
    if (!store || !key || store.length > kDataName || key.length > kDataName) return fail('DataStore names and keys are 1-' + kDataName + ' letters.');
    const read = () => {
      const row = [...this.sql.exec('SELECT value FROM gamedata WHERE game = ? AND store = ? AND key = ?', game, store, key)][0];
      return row ? JSON.parse(row.value) : null;
    };
    const write = (value) => {
      if (value === null || value === undefined) {
        this.sql.exec('DELETE FROM gamedata WHERE game = ? AND store = ? AND key = ?', game, store, key);
        return null;
      }
      const text = JSON.stringify(value);
      if (text.length > kDataValue) return fail('That\'s too much to save in one key (256 KB at most).');
      const isNew = read() === null;
      if (isNew) {
        const n = [...this.sql.exec('SELECT COUNT(*) AS n FROM gamedata WHERE game = ?', game)][0].n;
        if (n >= kDataKeys) return fail('This game has saved ' + kDataKeys + ' keys already. Remove some first.');
      }
      this.sql.exec('INSERT OR REPLACE INTO gamedata (game, store, key, value, updated) VALUES (?, ?, ?, ?, ?)', game, store, key, text, now());
      return null;
    };
    // Ordered stores (OrderedDataStore) also go to Supabase, for the leaderboards on the game's page.
    const mirror = (value) => { if (args.ordered === true) this.recordLeaderboard(asset, store, key, value); };
    if (name === 'data.get') return okay({ value: read() });
    if (name === 'data.set') {
      const bad = write(args.value === undefined ? null : args.value);
      if (!bad) mirror(args.value === undefined ? null : args.value);
      return bad || okay({});
    }
    if (name === 'data.increment') {   // in one step, so two servers adding at once both count
      const old = read();
      if (old !== null && typeof old !== 'number') return fail('IncrementAsync: that key doesn\'t hold a number.');
      const delta = typeof args.delta === 'number' && Number.isFinite(args.delta) ? args.delta : 1;
      const value = (old || 0) + delta;
      const bad = write(value);
      if (!bad) mirror(value);
      return bad || okay({ value });
    }
    return fail('Unknown request.');
  }

  // MessagingService: messages between the running servers of one game (every one of them
  // gets each message, the sender too; other games never see them). Only the host of a live
  // server of the game can send or read them. Servers ask for new ones about once a second.
  //   msg.publish {game, topic, message}  -> {}
  //   msg.poll    {game, after, topics[]} -> {server, messages: [{n, topic, message, sent}], last}
  //     server: false = you aren't running a server of it (the game keeps its messages on
  //     its own computer then). after: the last n you saw (leave it out to start from now).
  msgOp(name, me, args) {
    const game = this.assets.resolve(cleanText(typeof args.game === 'string' ? args.game : '', 80));
    const asset = this.assets.get(game);
    if (!asset || asset.kind !== 'game') return fail('That game isn\'t there.');
    const t = now();
    const mine = [...this.sessions.values()].filter((s) => s.host === me.id && this.assets.resolve(s.game) === game);
    const box = this.msgs.get(game) || { seq: 0, list: [] };
    while (box.list.length && (box.list[0].sent < t - kMsgKeep || box.list.length > kMsgKept)) box.list.shift();
    if (name === 'msg.poll') {
      if (!mine.length) return okay({ server: false, messages: [], last: 0 });
      const after = typeof args.after === 'number' && Number.isFinite(args.after) ? Math.floor(args.after) : -1;
      if (after < 0) return okay({ server: true, messages: [], last: box.seq });
      const from = after > box.seq ? 0 : after;   // (the server restarted since: start again)
      const topics = Array.isArray(args.topics) ? new Set(args.topics.filter((x) => typeof x === 'string').slice(0, 100)) : null;
      const out = [];
      let last = from;
      for (const m of box.list) {
        if (m.n <= from) continue;
        if (out.length >= kMsgPerPoll) break;
        last = m.n;
        if (!topics || topics.has(m.topic)) out.push(m);
      }
      if (out.length < kMsgPerPoll) last = Math.max(last, box.seq);
      return okay({ server: true, messages: out, last });
    }
    if (name === 'msg.publish') {
      if (!mine.length) return fail('MessagingService: only a running server of this game can send its messages.');
      const topic = typeof args.topic === 'string' ? args.topic : '';
      if (!topic || topic.length > kMsgTopic) return fail('MessagingService: topic names are 1-' + kMsgTopic + ' letters.');
      const message = args.message === undefined ? null : args.message;
      const size = new TextEncoder().encode(JSON.stringify(message)).length;
      if (size > kMsgSize) return fail('MessagingService: that message is ' + size + ' bytes; ' + kMsgSize + ' bytes (1 KB) is the most.');
      // Each server may send 150 + 60 per player a minute (all of yours together, if you run several).
      let allowed = 0;
      for (const s of mine) allowed += kMsgBase + kMsgPerPlayer * this.headcount(s);
      const key = me.id + '\n' + game;
      const times = (this.msgSent.get(key) || []).filter((x) => x > t - 60);
      if (times.length >= allowed) return fail('MessagingService: too many messages (' + allowed + ' a minute is the most for this server). Wait a moment.');
      times.push(t);
      this.msgSent.set(key, times);
      box.seq++;
      box.list.push({ n: box.seq, topic, message, sent: t });
      if (box.list.length > kMsgKept) box.list.shift();
      this.msgs.set(game, box);
      return okay({ n: box.seq, sent: t });
    }
    return fail('Unknown request.');
  }

  // MemoryStoreService: quick data shared by the running servers of one game (src/online/MemoryStore.h
  // lists the requests). Like MessagingService, only the host of a live server of the game can use it;
  // anyone else gets { ok: false, local: true } and the game keeps its MemoryStores to itself.
  memOp(name, me, args) {
    const game = this.assets.resolve(cleanText(typeof args.game === 'string' ? args.game : '', 80));
    const asset = this.assets.get(game);
    if (!asset || asset.kind !== 'game') return fail('That game isn\'t there.');
    let mine = false, players = 0;
    for (const s of this.sessions.values()) {
      if (this.assets.resolve(s.game) !== game) continue;
      players += this.headcount(s);
      if (s.host === me.id) mine = true;
    }
    if (!mine) return Object.assign(fail('MemoryStoreService: only a running server of this game can use its MemoryStores.'), { local: true });
    const store = this.memory.get(game) || new MemoryStore();
    store.players = players;
    const r = store.run(name, args || {}, now());
    if (store.empty) this.memory.delete(game); else this.memory.set(game, store);
    return r;
  }

  // Ask a game server machine with room to start `asset` (true if one is, or already was asked).
  // A public server unless `extra` says otherwise: { priv, code, owner } for someone's private
  // server, { continues } for one taking over from a host who left.
  startOnPool(asset, extra = {}) {
    const t = now();
    const what = extra.continues ? 'moved:' + extra.continues : extra.code ? 'code:' + extra.code : asset.id;
    let pick = null, pickFree = 0;
    for (const [cid, pool] of this.pools) {
      for (const [g, when] of pool.starting) if (t - when > kPoolStartWait) pool.starting.delete(g);
      if (pool.starting.has(what)) return true;   // on its way
      let running = 0;
      for (const s of this.sessions.values()) if (s.dedicated && s.host === pool.account) running++;
      const free = pool.slots - running - pool.starting.size;
      if (free > pickFree && this.conns.has(cid)) { pick = cid; pickFree = free; }
    }
    if (!pick) return false;
    const pool = this.pools.get(pick);
    pool.starting.set(what, t);
    const start = { t: 'start', game: asset.id, title: asset.name, max: clamp(asset.maxPlayers || kDefaultMax, 2, kMostPlayers) };
    if (extra.continues) start.continues = extra.continues;
    else if (extra.code) Object.assign(start, { private: true, code: extra.code, owner: extra.owner || '' });
    this.sendTo(this.conns.get(pick), start);
    return true;
  }

  sendTo(c, message) {
    try { c.ws.send(typeof message === 'string' ? message : JSON.stringify(message)); } catch { /* already gone */ }
  }

  relayRequest(c, req) {
    const reply = (r) => { r.t = 'relay'; this.sendTo(c, r); };
    const close = () => { c.closing = true; this.drop(c.id); };
    let checked;
    try { checked = this.checkRequest(req); } finally { this.flush(); }
    if (checked.bad) { reply(checked.bad); close(); return; }
    const { me, args, opName: op } = checked;
    const t = now();
    if (op === 'relay.pool') {   // a game server machine says it's ready to run games (staff only)
      if (!this.isStaff(me)) { reply(fail('Only Guts&Bolts staff can run game servers.')); close(); return; }
      c.mode = 'pool'; c.account = me.id;
      this.pools.set(c.id, { account: me.id, slots: clamp(Number.isInteger(args.slots) ? args.slots : 4, 1, kPoolMost), starting: new Map() });
      reply(okay({ pool: true }));
      this.scheduleSweep();
      return;
    }
    if (op === 'relay.host') {
      // A game server machine starting a game it was asked to: nobody plays on it, so the game
      // keeps going whoever leaves.
      const dedicated = !!args.dedicated && this.isStaff(me);
      let hosting = 0;
      for (const s of this.sessions.values()) if (s.host === me.id && !s.dedicated) hosting++;
      if (!dedicated && hosting >= kHostedEach) { reply(fail('You\'re already running ' + kHostedEach + ' servers.')); close(); return; }
      const s = { id: 's-' + randomHex(6), game: this.assets.resolve(cleanText(typeof args.game === 'string' ? args.game : '', 80)),
        title: say(typeof args.title === 'string' ? args.title : '', 60) || 'A game', host: me.id, owner: '', code: '',
        priv: !!args.private, created: t,
        max: clamp((this.assets.get(args.game) || {}).maxPlayers || (Number.isInteger(args.max) ? args.max : kDefaultMax), 2, kMostPlayers),
        control: c.id, players: new Set(), dedicated };
      if (dedicated) {
        // Someone's private server (we gave the machine its code and owner in startOnPool).
        const code = upper(cleanText(typeof args.code === 'string' ? args.code : '', 12));
        s.priv = !!args.private && !!code;
        if (s.priv) { s.code = code; s.owner = isHex(lower(str(args, 'owner')), 64, 64) ? lower(str(args, 'owner')) : ''; }
        for (const pool of this.pools.values()) {
          if (pool.account !== me.id) continue;
          pool.starting.delete(s.priv ? 'code:' + s.code : s.game);
          if (typeof args.continues === 'string') pool.starting.delete('moved:' + args.continues);
        }
      }
      // Taking over a server whose host left: same game, name, privacy and code, so everyone can
      // follow. (One of its players, or a game server machine.)
      const old = typeof args.continues === 'string' ? this.moved.get(args.continues) : null;
      if (old) {
        if (old.newId || (!dedicated && !old.members.includes(me.id))) { reply(fail('Someone else is already hosting the new server.')); close(); return; }
        Object.assign(s, { game: old.game, title: old.title, priv: old.priv, code: old.code, owner: old.owner, max: old.max });
        old.newId = s.id;
      }
      const banned = !dedicated && this.banMessageFor(this.assets.get(s.game), me);   // can't host a game you're banned from
      if (banned) { reply(fail(banned)); close(); return; }
      if (s.priv && !old && !dedicated) {
        const blocked = this.privateBlocked(me, s.game);
        if (blocked) { reply(fail(blocked)); close(); return; }
      }
      if (s.priv && !s.code) {
        do s.code = makeCode(); while ([...this.sessions.values()].some((x) => x.code === s.code));
      }
      c.mode = 'host'; c.account = me.id; c.session = s.id;
      if (!dedicated) c.playingSince = now();   // hosting from your own computer is playing too (close-friends.js)
      this.sessions.set(s.id, s);
      reply(okay({ session: s.id, code: s.code, private: s.priv }));
      return;
    }
    if (op === 'relay.join') {
      let s = null;
      const code = upper(cleanText(typeof args.code === 'string' ? args.code : '', 12));
      if (code) {
        for (const x of this.sessions.values()) if (x.code === code) s = x;
        if (!s) { reply(fail('There\'s no private server with that code (it may have closed).')); close(); return; }
      } else {
        s = this.sessions.get(typeof args.session === 'string' ? args.session : '') || null;
      }
      // Its host left: follow everyone to the new server (or be asked to host it).
      const old = !s && !code ? this.moved.get(typeof args.session === 'string' ? args.session : '') : null;
      let following = false;
      if (old && old.members.includes(me.id)) {
        s = old.newId ? this.sessions.get(old.newId) || null : null;
        if (!s) {
          if (old.newId) { reply(fail('The new server closed too.')); close(); return; }
          if (old.machineUntil) {
            if (t <= old.machineUntil) {   // a game server machine is starting it: everyone just waits
              reply({ ok: false, hostLeft: true, you: false, error: 'The host left. Moving to a new server...' });
              close();
              return;
            }
            old.machineUntil = 0; old.heirSince = t;   // it didn't: one of the players hosts it after all
          }
          if (t - old.heirSince > kHeirWait) { old.heir++; old.heirSince = t; }   // they didn't start it: next in line
          if (old.heir >= old.members.length) { reply(fail('That server has closed.')); close(); return; }
          reply({ ok: false, hostLeft: true, you: old.members[old.heir] === me.id, error: 'The host left. Moving to a new server...' });
          close();
          return;
        }
        following = true;
      }
      if (!s) { reply(fail('That server has closed.')); close(); return; }
      if (s.host === me.id && !s.dedicated) { reply(fail('That\'s your own server.')); close(); return; }
      const banned = this.banMessageFor(this.assets.get(s.game), me);   // banlists.js
      if (banned) { reply(fail(banned)); close(); return; }
      if (s.priv && !code && !following && !me.friends.includes(this.ownerOf(s)) && this.ownerOf(s) !== me.id) {
        reply(fail('That\'s a private server. You need to be the host\'s friend, or have its code.'));
        close();
        return;
      }
      let waiting = 0;
      for (const o of this.conns.values()) if (o.mode === 'pending' && o.session === s.id) waiting++;
      if (this.headcount(s) + 1 + waiting > s.max) { reply(fail('That server is full.')); close(); return; }
      c.mode = 'pending'; c.account = me.id; c.session = s.id; c.ticket = randomHex(16); c.since = t;
      const host = this.conns.get(s.control);
      if (host) this.sendTo(host, { t: 'incoming', ticket: c.ticket, account: me.id, name: me.name, guest: me.userId === 0 });
      this.scheduleSweep();
      return;
    }
    reply(fail('Unknown request.'));
    close();
  }

  relayAccept(c, ticket) {
    let joiner = null;
    if (typeof ticket === 'string' && ticket.length >= 16)
      for (const o of this.conns.values()) if (o.mode === 'pending' && o.ticket === ticket) joiner = o;
    const s = joiner && this.sessions.get(joiner.session);
    if (!joiner || !s) { this.drop(c.id); return; }
    joiner.mode = c.mode = 'pipe';
    joiner.peer = c.id; joiner.ticket = '';
    c.peer = joiner.id; c.session = s.id; c.account = s.host;
    s.players.add(joiner.id);
    joiner.playingSince = now();
    this.notePlayedTogether(s, joiner.account);   // close-friends.js
    this.sendTo(joiner, { t: 'relay', ok: true, title: s.title, session: s.id, game: s.game });
  }

  // A connection went away (or is being closed): take its pipe partner with it,
  // and a host's control line takes its whole server (GbServer::dropClients).
  drop(id) {
    const dead = new Set([id]);
    for (let grew = true; grew;) {
      grew = false;
      for (const d of [...dead]) {
        const c = this.conns.get(d);
        if (c && c.peer && !dead.has(c.peer)) { dead.add(c.peer); grew = true; }
      }
      for (const [sid, s] of this.sessions) {
        if (!dead.has(s.control)) continue;
        // The players stay together: remember them (longest-playing first) so one can host a new server.
        const members = [];
        // (Their pipes die with the host, but they're still here.)
        for (const p of s.players) { const pc = this.conns.get(p); if (pc && pc.account) members.push(pc.account); }
        if (members.length) {
          const m = { game: s.game, title: s.title, priv: s.priv, code: s.code, owner: this.ownerOf(s), max: s.max, members,
            heir: 0, heirSince: now(), newId: '', until: now() + kMoveWait, machineUntil: 0 };
          this.moved.set(sid, m);
          // A free game server machine takes it over, so nobody has to host it (and it won't
          // happen again when the next person leaves). If none is free, one of the players does.
          const asset = this.assets.get(s.game);
          if (asset && asset.kind === 'game' && this.startOnPool(asset, { continues: sid })) m.machineUntil = now() + kPoolStartWait;
        }
        for (const p of s.players) if (!dead.has(p)) { dead.add(p); grew = true; }
        this.sessions.delete(sid);
      }
    }
    for (const s of this.sessions.values()) for (const d of dead) s.players.delete(d);
    for (const d of dead) {
      this.pools.delete(d);
      const c = this.conns.get(d);
      if (!c) continue;
      if (c.playingSince && c.account) this.addPlaytime(c.account, now() - c.playingSince);   // close-friends.js
      this.conns.delete(d);
      if (c.mode === 'mcp') this.mcpGone(c);
      try { c.ws.close(1000, 'bye'); } catch { /* already closed */ }
    }
  }

  scheduleSweep() {
    if (this.sweepTimer || !this.conns.size) return;
    this.sweepTimer = setTimeout(() => { this.sweepTimer = null; this.sweep(); }, 5000);
  }
  sweep() {
    const t = now();
    for (const [id, m] of this.moved) if (t > m.until) this.moved.delete(id);
    for (const c of [...this.conns.values()]) {
      if (!this.conns.has(c.id)) continue;
      if (c.mode === 'pending') {
        const gone = !this.sessions.has(c.session);
        if (gone || t - c.since > kJoinWait) {
          this.sendTo(c, { t: 'relay', ok: false, error: gone ? 'That server just closed.' : 'The server\'s host didn\'t answer. Try another server.' });
          this.drop(c.id);
        }
        continue;
      }
      const quiet = t - c.lastActive;
      if (((c.mode === 'host' || c.mode === 'pool' || c.mode === 'mcp') && quiet > kHostSilence) || (c.mode === 'pipe' && quiet > kPipeSilence) ||
          (c.mode === 'request' && quiet > 120)) this.drop(c.id);
    }
    this.scheduleSweep();
  }

  onMessage(c, data) {
    c.lastActive = now();
    if (c.mode === 'pipe') {   // game traffic: pass it on untouched
      const peer = this.conns.get(c.peer);
      if (peer) { peer.lastActive = c.lastActive; try { peer.ws.send(data); } catch { this.drop(c.id); } }
      return;
    }
    if (c.mode === 'host' || c.mode === 'pending' || c.mode === 'pool') return;   // pings keep it alive
    const text = typeof data === 'string' ? data : new TextDecoder().decode(new Uint8Array(data));
    let req;
    try { req = JSON.parse(text); } catch { req = null; }
    if (!req || typeof req !== 'object' || Array.isArray(req)) { this.sendTo(c, fail('That wasn\'t a proper request.')); return; }
    if (c.mode === 'mcp' || req.op === 'mcp.serve') { this.mcpMessage(c, req); return; }   // a Studio serving connected apps (mcp-relay.js)
    if (req.t === 'accept') { this.relayAccept(c, req.ticket); return; }
    if (typeof req.op === 'string' && req.op.startsWith('relay.')) { this.relayRequest(c, req); return; }
    const t = Date.now();
    if (!c.window || t - c.window >= 10000) { c.window = t; c.sent = 0; }
    const reply = ++c.sent > kWsRequestsPer10s ? Object.assign(fail('Whoa, that\'s a lot of requests. Slow down a little.'), { slowDown: true })
      : this.handle(req, { ip: c.ip, device: c.device });
    if (reply.ok && reply.moderationActor) {
      this.trackBackgroundTask(
        this.scanModerationSubmission(req, reply.moderationActor, reply),
        'Fyxa WebSocket moderation scan');
    }
    if (reply.webJob || reply.iceJob || reply.fyxaCloud || reply.stripePortal || reply.discordStart) { this.sendTo(c, Object.assign(fail('Web requests go through /api.'), 'id' in req ? { id: req.id } : {})); return; }
    if ('id' in req) reply.id = req.id;
    this.sendTo(c, reply);
  }

  async fetch(request) {
    const url = new URL(request.url);
    // worker/mcp.js asking a Studio something (an internal address: requests from the internet never get here).
    if (url.hostname === 'gb.internal' && url.pathname === '/mcp-call' && request.method === 'POST') return this.mcpFetch(request);
    // worker/stripe.js passing on a paid membership or Bolts pack (also internal-only; club-pay.js).
    if (url.hostname === 'gb.internal' && url.pathname === '/stripe-event' && request.method === 'POST') {
      let job = null;
      try { job = JSON.parse(await request.text()); } catch { job = null; }
      let r;
      try { r = this.stripeEvent(job); } catch (e) { r = { ok: false, error: String(e && e.message || e), retry: true }; }
      return new Response(JSON.stringify(r), { headers: { 'content-type': 'application/json' } });
    }
    if (url.pathname === '/ws') {
      if (request.headers.get('Upgrade') !== 'websocket') return new Response('Expected a WebSocket.', { status: 426 });
      const pair = new WebSocketPair();
      const ws = pair[1];
      ws.accept();
      const c = { id: randomHex(8), ws, mode: 'request', account: '', session: '', ticket: '', peer: '', since: now(), lastActive: now(),
        ip: request.headers.get('x-gb-ip') || '', device: request.headers.get('x-gb-device') || '' };   // (worker/shield.js says who it is)
      this.conns.set(c.id, c);
      // Messages are handled one at a time, in order (some arrive as Blobs, which take a moment to read).
      let queue = Promise.resolve();
      ws.addEventListener('message', (e) => {
        queue = queue.then(async () => {
          if (!this.conns.has(c.id)) return;
          let data = e.data;
          if (typeof data !== 'string' && typeof data.arrayBuffer === 'function' && !(data instanceof ArrayBuffer)) data = await data.arrayBuffer();
          this.onMessage(c, data);
        }).catch(() => this.drop(c.id));
      });
      const gone = () => { if (this.conns.has(c.id)) this.drop(c.id); };
      ws.addEventListener('close', gone);
      ws.addEventListener('error', gone);
      this.scheduleSweep();
      return new Response(null, { status: 101, webSocket: pair[0] });
    }
    // GET /wear/<asset id>: a Studio-made accessory's 3D shape (or a bundle's / body part's body; public: anyone can see it worn),
    // so the website's 3D avatars draw hats, hair and the rest like the game does.
    // Gear too, but only its shape (no scripts), so item pictures are drawn from the item itself.
    if (url.pathname.startsWith('/wear/')) {
      const wantId = decodeURIComponent(url.pathname.slice(6));
      const a = this.assets.get(wantId);
      // A bundle piece: just that one part of its bundle's body.
      const piece = a ? null : this.bundlePiece(wantId);
      if (piece) {
        const raw = this.readFile(piece.bundle.id);
        let file = null;
        try { file = raw ? JSON.parse(new TextDecoder().decode(raw)) : null; } catch { file = null; }
        const part = file && file.format === 'gbbundle' && file.body && typeof file.body === 'object' ? file.body[piece.part] : null;
        if (!part) return new Response('No body.', { status: 404 });
        return new Response(JSON.stringify({ format: 'gbbundle', body: { [piece.part]: part } }),
          { headers: { 'content-type': 'application/json', 'cache-control': 'public, max-age=3600' } });
      }
      if (a && a.kind === 'gear') {
        const raw = this.readFile(a.id);
        let m = null;
        try { m = raw ? JSON.parse(new TextDecoder().decode(raw)) : null; } catch { m = null; }
        if (!m || !Array.isArray(m.nodes)) return new Response('No gear.', { status: 404 });
        const shape = (n) => (n && typeof n === 'object' && n.kind !== 'Script' && n.kind !== 'LocalScript' && n.kind !== 'ModuleScript' ? {
          kind: n.kind, shape: n.shape, mesh: n.mesh, pos: n.pos, rot: n.rot, size: n.size, color: n.color, material: n.material, texture: n.texture,
          transparency: n.transparency, children: (Array.isArray(n.children) ? n.children : []).map(shape).filter(Boolean),
        } : null);
        return new Response(JSON.stringify({ nodes: m.nodes.map(shape).filter(Boolean) }),
          { headers: { 'content-type': 'application/json', 'cache-control': 'public, max-age=3600' } });
      }
      // Bundles with a new body, and single body parts: just the body's meshes (the website
      // draws them in place of the normal body, like the game does).
      if (a && ((a.kind === 'bundle' && a.meta && a.meta.body) || a.kind === 'bodypart')) {
        const raw = this.readFile(a.id);
        let file = null;
        try { file = raw ? JSON.parse(new TextDecoder().decode(raw)) : null; } catch { file = null; }
        if (!file || file.format !== 'gbbundle' || !file.body || typeof file.body !== 'object') return new Response('No body.', { status: 404 });
        return new Response(JSON.stringify({ format: 'gbbundle', body: file.body }),
          { headers: { 'content-type': 'application/json', 'cache-control': 'public, max-age=3600' } });
      }
      const data = a && isAccessory(a.kind) && a.meta && a.meta.model ? this.readFile(a.id) : null;
      if (!data) return new Response('No accessory.', { status: 404 });
      return new Response(data, { headers: { 'content-type': 'application/json', 'cache-control': 'public, max-age=3600' } });
    }
    // GET /artpic/<piece>[/thumb]: a piece of art's picture (art.js).
    if (url.pathname.startsWith('/artpic/')) return this.artPictureResponse(url.pathname.slice(8));
    // GET /imgpic/<id>[/thumb]: a picture on G&B Image (image.js).
    if (url.pathname.startsWith('/imgpic/')) return this.imagePictureResponse(url.pathname.slice(8));
    // GET /sound/<id>: a sound's file, for the Audio portal's player (audio.js).
    if (url.pathname.startsWith('/sound/')) return this.audioSoundResponse(request, url.pathname.slice(7));
    // PUT /vidup/<id>, GET /vid/<id> and /vidthumb/<id>: a video's file and picture (videos.js).
    if (/^\/(vidup|vid|vidthumb)\//.test(url.pathname)) return this.videoFetch(request, url);
    // PUT /liveup/<id>, GET /live/<id>/<n> and /live/<id>/pic: a live stream's pieces and picture (streams.js).
    if (/^\/(liveup|live)\//.test(url.pathname)) return this.streamFetch(request, url);
    // GET /pasteraw/<id>: a paste's text alone (paste.js).
    if (url.pathname.startsWith('/pasteraw/')) return this.pasteRawResponse(url.pathname.slice(10));
    // GET /decal/<asset id or number>: a decal's picture (decals are always free and public), e.g. a hat's texture.
    if (url.pathname.startsWith('/decal/')) {
      const a = this.assets.get(decodeURIComponent(url.pathname.slice(7)).replace(/^gb:/, ''));
      const data = a && a.kind === 'decal' && !a.review ? this.readFile(a.id) : null;   // (not before the staff check)
      if (!data) return new Response('No picture.', { status: 404 });
      const jpg = data.length > 2 && data[0] === 0xff && data[1] === 0xd8;
      return new Response(data, { headers: { 'content-type': jpg ? 'image/jpeg' : 'image/png', 'cache-control': 'public, max-age=86400' } });
    }
    // GET /shot/<game id>/<screenshot id>: one of a game's screenshots (public like its thumbnail;
    // a screenshot's id is random and new for every picture, so it can be cached for good).
    if (url.pathname.startsWith('/shot/')) {
      const [gameId, shotId] = url.pathname.slice(6).split('/').map((x) => { try { return decodeURIComponent(x || ''); } catch { return ''; } });
      const a = this.assets.get(gameId);
      const sh = a && a.kind === 'game' && (a.shots || []).find((x) => x.id === shotId);
      const data = sh ? this.readFile('shot:' + a.id + ':' + sh.id) : null;
      if (!data) return new Response('No picture.', { status: 404 });
      const type = { png: 'image/png', jpg: 'image/jpeg', webp: 'image/webp' }[pictureType(data)] || 'application/octet-stream';
      return new Response(data, { headers: { 'content-type': type, 'cache-control': 'public, max-age=31536000, immutable', 'x-content-type-options': 'nosniff' } });
    }
    // GET /avatar/<user number>.png: the avatar picture connected apps (like Lyreto) show. Only
    // people who connected an app have one.
    if (url.pathname.startsWith('/avatar/')) {
      const r = this.connectOpen('connect.avatarPicture', { id: url.pathname.slice(8).replace(/\.png$/, '') });
      if (!r.ok) return new Response('No picture.', { status: 404 });
      return new Response(b64ToBytes(r.data), { headers: { 'content-type': 'image/png', 'cache-control': 'public, max-age=3600', 'x-content-type-options': 'nosniff' } });
    }
    // GET /thumb/<asset id> and /icon/<asset id>: a game's picture and icon (public, so pages can show them directly).
    if (url.pathname.startsWith('/thumb/') || url.pathname.startsWith('/icon/')) {
      const icon = url.pathname.startsWith('/icon/');
      const id = decodeURIComponent(url.pathname.slice(icon ? 6 : 7));
      const a = this.assets.get(id);
      let data = a && !a.review && (icon ? a.icon : a.thumb) ? this.readFile((icon ? 'icon:' : 'thumb:') + a.id) : null;
      // Shirts and pants: their picture is the item itself (the template), for the 3D mannequins.
      if (!data && !icon && a && !a.review && (a.kind === 'shirt' || a.kind === 'pants') && a.meta && a.meta.image) data = this.readFile(a.id);
      if (!data) return new Response('No picture.', { status: 404 });
      const jpg = data[0] === 0xff && data[1] === 0xd8;
      return new Response(data, { headers: { 'content-type': jpg ? 'image/jpeg' : 'image/png', 'cache-control': 'public, max-age=86400' } });
    }
    // POST /api/bridge/lyreto: Lyreto's server talking to the gateway (chats.js; signed, not a person).
    if (url.pathname === '/api/bridge/lyreto' && request.method === 'POST') {
      let body;
      try { body = await readLimitedText(request, 64 * 1024); } catch { body = null; }
      if (body === null) return json(fail('That wasn\'t a proper request.'), 400);
      const r = await this.bridgeRequest(request, body);
      if (this.livePings.length) await this.sendLivePings();
      if (this.bridgeOut.length) await this.bridgeFlush();
      return json(r, r.ok ? 200 : 400);
    }
    // POST /api: one request, one answer. Enforce the byte limit here too: the
    // Worker may forward requests directly to this Durable Object without reading them.
    let text;
    try { text = await readLimitedText(request, MAX_API_BODY); } catch { return json(fail('That wasn\'t a proper request.'), 400); }
    if (text === null) return json(fail('That\'s too big to send.'), 413);
    let req;
    try { req = JSON.parse(text); } catch { req = null; }
    if (!req || typeof req !== 'object' || Array.isArray(req)) return json(fail('That wasn\'t a proper request.'), 400);
    if (typeof req.op === 'string' && req.op.startsWith('relay.')) return json(fail('Multiplayer needs the Guts&Bolts app.'));
    const h = request.headers;   // (set by worker/shield.js, which replaces anything a visitor sent in them)
    let answer = this.handle(req, { ip: h.get('x-gb-ip') || '', web: h.get('x-gb-web') === '1', human: h.get('x-gb-human') === '1', sitekey: h.get('x-gb-sitekey') || '',
      device: h.get('x-gb-device') || '' });   // (device: the website's gb_dev cookie, for farmguard.js)
    if (answer.ok && answer.moderationActor) {
      this.trackBackgroundTask(
        this.scanModerationSubmission(req, answer.moderationActor, answer),
        'Fyxa HTTP moderation scan');
    }
    if (answer.ok && req.op === 'notes.list' && answer.me && answer.me.id) {
      try {
        if (this.hasSupabaseOutbox()) await this.flushSupabaseOutbox();
        const archived = await listSupabaseNotifications(this.env, answer.me.id, 200);
        const merged = new Map();
        for (const row of archived) {
          const at = Math.floor(Date.parse(row.created_at) / 1000) || 0;
          merged.set(row.id, { id: row.id, kind: row.kind, text: row.message, about: row.about || '',
            at, read: !!row.read_at });
        }
        for (const note of answer.notes || []) {
          const old = merged.get(note.id);
          merged.set(note.id, old ? Object.assign(old, note, { read: !!(old.read || note.read) }) : note);
        }
        answer.notes = [...merged.values()].sort((a, b) => b.at - a.at).slice(0, 200);
      } catch { /* The native Durable Object notification list remains available. */ }
    }
    if (answer.ok && req.op === 'notes.read' && answer.me && answer.me.id) {
      try { await markSupabaseNotificationsRead(this.env, answer.me.id); } catch { /* Native read state remains authoritative. */ }
    }
    if (this.hasSupabaseOutbox()) {
      const delivery = this.flushSupabaseOutbox();
      if (typeof this.ctx.waitUntil === 'function') this.ctx.waitUntil(delivery);
      else await delivery;
    }
    if (this.activeForget.length) await this.sendActiveForgets();
    if (answer.ok && answer.supabase) answer = await this.supabaseFollowUp(answer);
    if (answer.ok && answer.translate) answer = await this.translate(answer);
    if (answer.ok && answer.fyxaCloud) answer = await this.fyxaCloudAnswer(answer);
    if (answer.ok && answer.stripePortal) answer = await this.clubPortalAnswer(answer);
    if (answer.ok && answer.discordStart) answer = await this.discordStartAnswer(answer);   // discord-link.js
    if (answer.ok && answer.fyxaHome) answer = await this.fyxaHomeAnswer(answer);
    if (answer.ok && answer.webJob) answer = await this.webFetch(answer);
    if (answer.ok && answer.iceJob) answer = await this.iceFetch(answer);
    if (this.bridgeOut && this.bridgeOut.length) {
      const sending = this.bridgeFlush();
      if (typeof this.ctx.waitUntil === 'function') this.ctx.waitUntil(sending);
      else await sending;
    }
    if (this.outbox.length) await this.sendMail();
    if (this.lyretoQueue.length) await this.fetchLyretoCards();
    if (this.env.SUPABASE_URL && now() - (this.numbersAt || 0) >= 300) {
      const reading = this.recordDailyNumbers();
      if (typeof this.ctx.waitUntil === 'function') this.ctx.waitUntil(reading);
      else await reading;
    }
    if (now() - (this.waitingCheckedAt || 0) >= 300) {
      const opening = this.openWaitingGames();
      if (typeof this.ctx.waitUntil === 'function') this.ctx.waitUntil(opening);
      else await opening;
    }
    if (this.livePings.length) {
      const pings = this.sendLivePings();
      if (typeof this.ctx.waitUntil === 'function') this.ctx.waitUntil(pings);
      else await pings;
    }
    return json(answer);
  }
}

function isJson(bytes) {
  try { JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(bytes)); return true; } catch { return false; }
}

export function json(obj, status = 200) {
  return new Response(JSON.stringify(obj), { status, headers: { 'content-type': 'application/json', 'cache-control': 'no-store' } });
}

installMcpRelay(GbServerObject);
installGameWeb(GbServerObject);
installChats(GbServerObject);
installBanLists(GbServerObject);
installNotifyPrefs(GbServerObject);
installMentions(GbServerObject);
installCloseFriends(GbServerObject);
installGameTakedown(GbServerObject, cleanText);   // game-takedown.js
installGameFeedback(GbServerObject, say);
installCreatorSubs(GbServerObject, say);
installJobs(GbServerObject, say);
installEarnings(GbServerObject);
installCreatorDashboard(GbServerObject);
installTesters(GbServerObject);
installFyxaCloud(GbServerObject);
installClubPay(GbServerObject);
installRatings(GbServerObject);
installLicenses(GbServerObject);
installLaunchpad(GbServerObject);
installBackgrounds(GbServerObject);
installExperiments(GbServerObject);
installJourneys(GbServerObject);
installPromoText(GbServerObject);
installShareLinks(GbServerObject);
installArt(GbServerObject);
installAudio(GbServerObject);
installPaste(GbServerObject);
installCalendar(GbServerObject);
installJams(GbServerObject);   // jams.js (after the calendar: it wraps calendarJson/calendarOp)
installConvention(GbServerObject);   // convention.js (after the calendar too)
installTournaments(GbServerObject);   // tournaments.js
installWatchParties(GbServerObject);   // watch-parties.js
installSpaces(GbServerObject);   // personal-spaces.js
installDiscover(GbServerObject);   // discover.js
installSiteSearch(GbServerObject, isCatalogItem);   // sitesearch.js
installGroupPages(GbServerObject, say);
installGroupChannels(GbServerObject, say);   // group-channels.js
installPress(GbServerObject);
installDiscordPress(GbServerObject);
installDiscordLink(GbServerObject);   // discord-link.js (wraps op() for discord.* requests)
installImage(GbServerObject);
installBoards(GbServerObject);
installLeaderboards(GbServerObject);
installSeo(GbServerObject, { isCatalogItem });   // (isCatalogItem: which kinds the sitemap lists at /items)
installVideos(GbServerObject);
installConnectDevice(GbServerObject, { hashHex, randomHex });   // connect-device.js: desktop apps link with a code
installStreams(GbServerObject);
installAcademy(GbServerObject);
installMissions(GbServerObject);   // missions.js (wraps op() to count missions)
installLevels(GbServerObject);   // levels.js (wraps op() and meJson(): keep it last, apart from the Assembly Line)
installAssemblyLine(GbServerObject);   // assembly-line.js (wraps giveXp() from levels.js, so it comes right after)
installCosmetics(GbServerObject);   // cosmetics.js (profile rewards the Assembly Line gives)
installFarmGuard(GbServerObject, hashHex);   // farmguard.js (wraps add(), op() and handle() around everything, levels.js too)
