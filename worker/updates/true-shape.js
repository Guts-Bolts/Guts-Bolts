export default {
  id: 'true-shape', name: 'True Shape', version: '0.8.3', time: 1797350870, tag: 'Engine',
  summary: 'Mesh parts now bump into things with their real shape, not the invisible box around them.',
  items: [
    'A round rock rolls like a rock, and things can fall past its empty corners',
    'Characters, raycasts and shapecasts all use the real shape too',
    'Set CollisionFidelity to "Box" to get the old box back, and meshes that nearly fill their box keep the cheaper box',
  ],
};
