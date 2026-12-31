export default {
  id: 'quiet-restarts', title: 'Fewer database writes', status: 'done', version: '0.8.4', pr: 604, time: 1798716000,
  text: 'The server only writes an asset whose saved row would change (it used to write about 230 built-in items every time it started), and saves when someone was last seen once a minute. Cloudflare\'s free plan allows 100,000 rows written a day; the server went past that on Dec 31 2026 and went offline until the daily reset.',
};
