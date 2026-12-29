export default {
  id: 'moves-by-number', name: 'Moves by Number', version: '0.8.4', time: 1798533600, tag: 'Studio',
  summary: 'Animations you publish from Studio now have an ID you can copy and play from any script.',
  items: [
    'Publish an animation in the Animation Editor, then press Copy ID',
    'In a script, set an Animation\'s AnimationId to that ID (like "gb:1234") and LoadAnimation plays it',
    'A plain number works too: anim.AnimationId = 1234',
    'Private animations stay out of the Library but still play in your own games',
    'If an ID can\'t be played (not an animation, deleted, or you\'re offline), Output says why',
  ],
};
