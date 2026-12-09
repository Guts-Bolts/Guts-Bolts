// "Friends playing" with Join buttons (website/app/friendsplaying.js) on Home and the Friends page.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { friendsPlaying, friendsPlayingBox } from '../../website/app/friendsplaying.js';

const app = readFileSync(new URL('../../website/app/app.js', import.meta.url), 'utf8');
const index = readFileSync(new URL('../../website/app/index.html', import.meta.url), 'utf8');

const friend = (id, name, playing) => ({ id: 'acc' + id, userId: id, username: name, name, online: true, playing });

test('friends in the same server share one card; joinable servers come first', () => {
  const groups = friendsPlaying([
    friend(1, 'Ann', { game: 'g1', title: 'Obby', session: 's1', full: false }),
    friend(2, 'Bob', { game: 'g2', title: 'Hidden', session: null, full: false }),
    friend(3, 'Cy', { game: 'g1', title: 'Obby', session: 's1', full: false }),
    friend(4, 'Dee', null),
  ]);
  assert.equal(groups.length, 2);
  assert.equal(groups[0].session, 's1');
  assert.deepEqual(groups[0].friends.map((p) => p.username), ['Ann', 'Cy']);
  assert.equal(groups[1].session, null);
});

test('the box has a Join button for joinable servers, and nothing when nobody plays', () => {
  assert.equal(friendsPlayingBox([friend(4, 'Dee', null)]), '');
  const box = friendsPlayingBox([friend(1, 'Ann', { game: 'g1', title: 'Obby', session: 's1' }),
    friend(2, 'Bob', { game: 'g2', title: 'Tag', session: null }),
    friend(5, 'Eve', { game: 'g3', title: 'Race', session: 's3', full: true })]);
  assert.match(box, /Friends playing \(3\)/);
  assert.match(box, /data-act="joinServer" data-id="g1" data-name="Obby" data-server="s1">Join</);
  assert.match(box, /Can't join/);
  assert.match(box, /data-server="s3" disabled[^>]*>Full</);
  assert.match(box, /data-thumb="g1"/);
});

test('names and titles are escaped', () => {
  const box = friendsPlayingBox([friend(1, '<b>x</b>', { game: 'g"1', title: '<script>', session: 's1' })]);
  assert.doesNotMatch(box, /<script>|<b>x<\/b>/);
  assert.match(box, /&lt;script&gt;/);
});

test('the limit leaves a "more" link', () => {
  const list = [1, 2, 3].map((i) => friend(i, 'P' + i, { game: 'g' + i, title: 'G' + i, session: 's' + i }));
  const box = friendsPlayingBox(list, { limit: 2, more: '#/friends' });
  assert.equal((box.match(/class="fp-card"/g) || []).length, 2);
  assert.match(box, /href="#\/friends">1 more game/);
});

test('the Friends page shows the box (Home has the friends row instead), and its styles are loaded', () => {
  assert.match(app, /import \{ friendsPlayingBox \} from '\.\/friendsplaying\.js'/);
  assert.match(app, /\$\{raw\(friendsRowBox\(friends/);   // (friendsrow.js: the row with a Join card per friend)
  assert.match(app, /\$\{raw\(friendsPlayingBox\(r\.friends\)\)\}/);
  assert.match(index, /href="friendsplaying\.css"/);
});
