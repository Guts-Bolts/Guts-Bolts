export default {
  id: 'pre-flight-check', name: 'Pre-Flight Check', version: '0.8.3', time: 1796685362, tag: 'Studio',
  summary: 'A Check my game button that finds what would break before people play.',
  items: [
    'New Check Game button on the HOME and TEST tabs (also in the View menu, Search and the Publish window)',
    'It looks over the whole game: no SpawnLocation, a hidden or loose spawn, a team with no spawn, nothing to stand on',
    'Scripts: Lua errors, likely typos (with the line), disabled or empty scripts, LocalScripts where they never run',
    'Physics and settings: parts that fall through the floor, a big floor that isn\'t anchored, gravity at 0, fog too thick to see',
    'Each problem says what to do in plain words, with Show me and a Fix it button for the safe ones (Ctrl+Z undoes it)',
    'Fyxa and connected AI apps get the same list from validate_scene, with the fixes ready to run',
  ],
};
