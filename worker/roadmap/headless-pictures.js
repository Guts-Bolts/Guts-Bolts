export default {
  id: 'headless-pictures', title: 'Game servers and tests no longer crash on a game\'s pictures', status: 'done', version: '0.8.3', pr: 551, time: 1798156000,
  text: 'With no graphics card (game servers, the automatic tests), the engine asked for a game\'s UI pictures anyway and crashed. Now it simply skips them, so Ball Bearing Bash\'s screen test runs again.',
};
