export default {
  id: 'rust-engine', title: 'Moving the engine to Rust, one piece at a time', status: 'working', version: '', pr: 588, time: 1798606829,
  text: 'Parts of the engine move from C++ to Rust bit by bit, starting with the ones that read files other people made (downloaded models and game files), where Rust\'s memory checks stop a broken file from crashing the game. Everything else keeps working in C++ meanwhile, and every piece is measured before and after. The plan is in docs/engine/rust.md.',
};
