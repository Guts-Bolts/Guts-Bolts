export default {
  id: 'fill-in-the-blanks', name: 'Fill in the Blanks', version: '0.8.4', time: 1798530000, tag: 'Studio',
  summary: 'Studio features that looked real but did nothing now actually work.',
  items: [
    'Properties can now pick objects: an IKControl\'s EndEffector, Target, ChainRoot and Pole, a mover\'s attachments, a Weld\'s Part0/Part1 and a Highlight or BillboardGui\'s Adornee all get a searchable list and a "Use selected" button',
    'IKControl can be added from Insert Object, and it now bends real elbows and knees on B15 bodies (ChainRoot and Pole work too)',
    'Plugins can use game:GetService("Selection") to read and change what is selected',
    'Adding a Script no longer fills Output with warnings about clothing and other classes',
    'The Project Dependency Map no longer shows an error box over its graph',
  ],
};
