export default {
  id: 'pedal-to-the-metal', name: 'Pedal to the Metal', version: '0.8.3', time: 1797902611, tag: 'Engine',
  summary: 'Pressing Play in a big game with tens of thousands of parts runs more than twice as smoothly, and the stutters are gone.',
  items: [
    'Physics, rays and the water used to work out where each part is by going up through all its parents, again and again. They now work it out once on the way down',
    'A game where every part is anchored skips building the moving-part physics entirely, and the water only looks at the parts around it once some liquid is poured',
    'Your character only checks the parts close to where it is walking, instead of every part in the game',
    'The room echo check sends all its rays in one go, so it no longer makes the game stutter twice a second',
    'In our 20,000 part test city, a step of Play went from about 46 ms to 18 ms, and the slowest step from about 160 ms to 27 ms',
    'Things move, bump, splash and sound exactly as before',
  ],
};
