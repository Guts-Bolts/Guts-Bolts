export default {
  id: 'just-the-facts', name: 'Just the Facts', version: '0.8.3', time: 1796773132, tag: 'Website',
  summary: 'ContentForge looks up real facts before it writes, and checks every number in the script.',
  items: [
    'Before writing a video, ContentForge reads about the topic on Wikipedia and gives the AI those facts to use',
    'Every number in the script and its diagrams is checked against the facts, and a guessed one is sent back to be fixed',
    'A new Fact check card shows each number with a green tick or an orange question mark, plus links to the pages used',
    'If a number still cannot be found, that video waits in the Queue for your OK instead of going out with a guess',
    'Make videos now checks FFmpeg, the voice, disk space and the AI writer first, and says what to fix',
    'If the diagrams or presenter break a render, the video is made again in simple mode instead of failing',
    'Pictures are found side by side, and the writer model stays loaded between videos, so batches go faster',
  ],
};
