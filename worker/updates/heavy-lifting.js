export default {
  id: 'heavy-lifting', name: 'Heavy Lifting', version: '0.8.4', time: 1798663964, tag: 'Engine',
  summary: 'Physics now uses every core of your processor for the part that pushes touching parts apart, so games with lots of loose parts run smoother.',
  items: [
    'The physics step that stops touching parts pushing into each other (the slowest part of physics) now runs on every core, in new Rust code',
    'Separate groups of parts (towers, piles, cars) are worked out at the same time on different cores',
    'Everything moves exactly as before: a test plays three big games both ways and checks every part ends up in the very same spot',
    'About 2x faster physics in a game with 48 crate towers on a 4-core computer, and about 1.3x in one big pile',
    'Joints like welds, hinges and ropes still work the same way, and the web player keeps using one core',
  ],
};
