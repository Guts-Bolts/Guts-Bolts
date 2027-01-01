export default {
  id: 'elbow-grease', name: 'Elbow Grease', version: '0.8.4', time: 1798761432, tag: 'Engine',
  summary: 'Finding which parts touch each other now uses every core too, so big piles and crowded games get another physics speed-up.',
  items: [
    'Physics now checks which parts are touching on every core of your processor, in games with 256 or more loose parts',
    'Each core checks its own share of the parts, and the results are put back together in the same order, so everything still moves exactly as before',
    'About 10 to 15% faster physics on top of Heavy Lifting: a big pile of crates is now about 1.5x faster than before both updates',
    'Small games keep using one core for this, where sharing the work would cost more than it saves',
  ],
};
