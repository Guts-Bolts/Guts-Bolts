export default {
  id: 'breathing-space', name: 'Breathing Space', version: '0.8.4', time: 1798535935, tag: 'Engine',
  summary: 'Big games with tens of thousands of parts run about three times faster in Play.',
  items: [
    'Ladders, seats and water are only looked for near your character, instead of in every part of the game, every frame',
    'A game where nothing is loose (most maps) no longer walks every part again just to find nothing to move',
    'Sounds, joints and videos are found from a list that is kept until something is added or removed, not by walking the whole game each frame',
    'Liquid only lists the parts it could bump into while there is liquid about',
    'Looking up a part that is gone no longer makes the game list every part it has again',
    'On a 20,000 part test city, one step of Play went from about 30-45 ms to about 11-15 ms',
  ],
};
