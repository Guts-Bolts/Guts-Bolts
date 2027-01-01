export default {
  id: 'no-place-like-home', name: 'No Place Like Home', version: '0.8.4', time: 1798698431, tag: 'Studio',
  summary: 'Pictures and sounds that only live on your computer get uploaded when you publish, so every player sees and hears them.',
  items: [
    'Publishing a game now uploads any picture or sound it uses from your own computer first, and swaps in its gb: id, so other players get it too',
    'If a file can\'t be uploaded as it is (a folder a script adds names to, a missing file, a .tga picture...), Publish says which one, where it is and how to fix it',
    'The Publish window lists the files only on your computer before you press anything',
    'New upload_asset AI tool: AI agents like Codex upload a picture, a sound or a whole folder and get a gb: id for each, instead of writing a path on your computer into the game',
    'The AI tools\' guide tells agents never to use a path on your computer, and Check my game finds any that are already there',
    'The website refuses a game that still points at a file on its maker\'s computer, and the message never shows your folders',
    'Sounds and pictures a script uses by their gb: id now download with the game, so they work the first time',
  ],
};
