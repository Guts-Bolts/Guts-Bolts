export default {
  id: 'quiet-restarts', name: 'Quiet Restarts', version: '0.8.4', time: 1798716000, tag: 'Server',
  summary: 'The game server writes far less to its database, so it stays well under the free daily limit that took it offline on New Year\'s Eve.',
  items: [
    'When the server starts up again (many times a day when nobody\'s on), it no longer writes every built-in item again: only items that changed are saved',
    'When someone was last seen is saved once a minute instead of on every request (online still updates right away)',
    'Together that cuts about four of every five rows the server wrote in a day',
  ],
};
