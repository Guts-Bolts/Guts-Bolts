export default {
  id: 'tight-squeeze', name: 'Tight Squeeze', version: '0.8.4', time: 1798662900, tag: 'Engine',
  summary: 'Imported place and model files are now unpacked by Rust, so one wrong number in a broken file can no longer use up all your memory.',
  items: [
    'Binary place and model files (.rbxl and .rbxm) are unpacked piece by piece by new Rust code',
    'A piece that claims to unpack to more than 512 MB is refused, where before the game tried to make room for up to 4 GB and could crash',
    'Pieces stored without packing are read straight from the file, without a copy',
    'Every file that loads today unpacks exactly the same: a test compares both versions on 30,000 broken copies',
  ],
};
