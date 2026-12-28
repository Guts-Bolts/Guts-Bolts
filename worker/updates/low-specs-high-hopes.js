export default {
  id: 'low-specs-high-hopes', name: 'Low Specs, High Hopes', version: '0.8.4', time: 1798490349, tag: 'Engine',
  summary: 'Fewer Studio crashes, and Medium graphics made to run smoothly on weak computers like an Intel Celeron.',
  items: [
    'Fixed a Studio crash when the AI assistant looked up the list of built-in sounds',
    'Dynamic resolution: when a game gets heavy, it draws fewer pixels for a moment instead of stuttering (you can turn it off in Settings)',
    'The edge smoother on Medium and Low does about 40% less work for nearly the same look',
    'Dark-corner shading (ambient occlusion) on Low and Medium is drawn at half size, which makes Low about 25% faster',
    'Small Intel graphics chips (Celeron, Pentium Silver) get their own safe settings, and Auto starts them at Medium instead of guessing',
    'Auto graphics now measures each level for real on the first start, and stops lowering graphics when the slow part is the game itself (scripts, physics) instead of drawing',
    'New crash-hunting build and a Studio stress tester for finding crashes before players do',
  ],
};
