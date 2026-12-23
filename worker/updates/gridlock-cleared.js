export default {
  id: 'gridlock-cleared', name: 'Gridlock Cleared', version: '0.8.3', time: 1797883376, tag: 'Studio',
  summary: 'Studio no longer crawls when you open or import a whole game with tens of thousands of parts.',
  items: [
    'Studio used to save your whole game to text every frame to spot changes for Undo. On big games it now takes a quick fingerprint instead and only does the full check when something changed',
    'The Explorer only draws the rows you can see, so a game with 20,000 objects scrolls as smoothly as a small one. Searching it is quicker too',
    'Shadows draw every copy of the same shape in one go, and work out what casts a shadow once a frame instead of once for every shadow map',
    'Working out where each part is (for drawing, shadows, clicking and physics) is about twice as fast',
    'In our 20,000 part test city, a Studio frame went from about 610 ms to 240 ms on a computer with no graphics card, and the time spent checking for changes went from about 125 ms a frame to about 1 ms',
    'Undo, Redo and Save always catch up on the latest change first, so nothing is lost',
  ],
};
