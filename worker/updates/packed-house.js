export default {
  id: 'packed-house', name: 'Packed House', version: '0.8.4', time: 1798542000, tag: 'Engine',
  summary: 'Published games take up about half the room, so nearly twice as many parts fit.',
  items: [
    'Numbers are saved as short as they can be (83.3, not 83.30000305175781) and still load back exactly the same',
    'Parts leave out the settings every part has anyway (anchored, can collide, casts shadow, Plastic, see-through 0)',
    'A 20,000 part test city went from 7.6 MB to 4.2 MB, so about 115,000 parts like it fit in the 24 MB limit (it was about 63,000)',
    'Library models and gear are saved the same short way',
    'Fyxa can build up to 10,000 parts in one go (it was 2,000)',
    'Publish no longer warns about lag at 700 parts: the warning now comes at 30,000 parts, and Performance Doctor at 25,000',
  ],
};
