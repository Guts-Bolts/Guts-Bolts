export default {
  id: 'physics-cores', title: 'Physics on every core', status: 'working', version: '', pr: 594, time: 1798663964,
  text: 'Physics used to run on one processor core. Piece by piece it moves to Rust and shares the work between cores, without changing how anything moves: first the step that pushes touching parts apart (about 2x faster with many separate stacks), then finding which parts touch (another 10-15%).',
};
