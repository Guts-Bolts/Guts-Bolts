export default {
  id: 'crash-cushion', name: 'Crash Cushion', version: '0.8.4', time: 1798608339, tag: 'Engine',
  summary: 'The first piece of the engine written in Rust: the reader for imported .mesh models, which a broken or booby-trapped file can no longer use to crash the game.',
  items: [
    'Imported .mesh model files (the 3D shapes behind accessories and MeshParts) are now read by new Rust code, which checks it never reads outside the file',
    'It gives exactly the same shapes as before: a test feeds both readers the same files, plus over 50,000 broken copies, and they must match',
    'If the Rust reader ever hits a problem, the game quietly uses the old reader instead of crashing',
    'Just as fast as before, and a little faster on newer chunked files',
    'The start of moving the engine to Rust bit by bit, starting with the parts that read files other people made',
  ],
};
