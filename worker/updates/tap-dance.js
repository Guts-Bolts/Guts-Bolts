export default {
  id: 'tap-dance', name: 'Tap Dance', version: '0.8.4', time: 1798662000, tag: 'Engine',
  summary: 'Liquid taps no longer make big games check every part, every frame.',
  items: [
    'The liquid remembers which taps, emitters and kinds of liquid a game has, and only looks through every part again a few times a second or when something is added or removed',
    'Hiding or renaming a tap still stops it at once, and a part renamed into a tap starts pouring within a quarter of a second',
    'On a 20,000 part test city, the water part of each Play step went from about 0.8 ms to 0.17 ms',
  ],
};
