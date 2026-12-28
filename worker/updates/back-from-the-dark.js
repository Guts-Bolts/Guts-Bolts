export default {
  id: 'back-from-the-dark', name: 'Back From the Dark', version: '0.8.4', time: 1798488347, tag: 'Engine',
  summary: 'The Very Low graphics setting shows the whole map again, instead of only the glowing parts.',
  items: [
    'Fixed Very Low graphics making the map look invisible in every game: the ground, walls and props came out pitch black and blended into the sky',
    'It happened whenever shadows were off, so Auto\'s "Low (no shadows)" step and your own mixes with shadows unticked had it too',
    'Parts were being drawn inside-out (only their dark inside faces showed). They are now drawn the same way on every quality level',
    'A new check takes a picture on every quality level and fails if the map goes dark again',
  ],
};
