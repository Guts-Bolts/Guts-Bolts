export default {
  id: 'sit-tight', name: 'Sit Tight', version: '0.8.4', time: 1798632000, tag: 'Engine',
  summary: 'Parts that stay put cost almost nothing in Play, so big maps run smoother still.',
  items: [
    'Each frame, parts that did not move reuse where they were last frame instead of being worked out again',
    'Anything that moves, turns, changes size or shape, or sits in a model that moved is still worked out fresh',
    'On a 20,000 part test city, one step of Play went from about 4.3-5 ms to about 2.6 ms',
  ],
};
