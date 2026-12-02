export default {
  id: 'cut-the-strings', name: 'Cut the Strings', version: '0.8.2', time: 1796068356, tag: 'Engine',
  summary: 'Roblox-style ragdoll scripts work now: switch a character\'s Motor6D joints off and the body goes floppy, switch them back on and it gets up.',
  items: [
    'The usual Roblox ragdoll script (turn each Motor6D off and put a BallSocketConstraint in its place) now really ragdolls the character instead of doing nothing',
    'Turning the joints off any way works: motor.Enabled = false, motor:Destroy() or motor.Part1 = nil',
    'Turn the Motor6Ds back on and the character stands up where the body lies; respawning gives a fresh body with all its joints',
    'Letting just one arm go limp doesn\'t knock the whole body over',
    'NPCs can be ragdolled too: the Motor6D trick, PlatformStand, and ChangeState(Ragdoll / Physics / GettingUp) all work on them now',
    'In multiplayer, a server Script that ragdolls another player (or sets their PlatformStand) now reaches that player\'s screen',
    'Humanoid:GetState() says "Physics" while a body is floppy this way',
  ],
};
