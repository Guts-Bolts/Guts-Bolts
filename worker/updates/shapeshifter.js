export default {
  id: 'shapeshifter', name: 'Shapeshifter', version: '0.8.2', time: 1796173830, tag: 'Studio',
  summary: 'Games pick what players spawn as: the classic B6 body, the new B15 body, or a character you build yourself. And like Roblox, the character stays out of the way in Studio until you press Play.',
  items: [
    'New Avatar button on the Home tab (and Avatar Settings on the Avatar tab): choose B6 or B15 for your game',
    'B15 bodies have 15 parts (upper and lower arms and legs, hands, feet, two torso halves) with Roblox\'s joint names, and they walk, jump, climb and swim',
    'Make your own player: put a Model called StarterCharacter in StarterPlayer, or press "Make one from B6 / B15" and change it however you like',
    'Everyone spawns as a copy of your StarterCharacter, in Studio, in published games and in multiplayer (players\' own avatars aren\'t put on it, like Roblox)',
    'The player\'s character no longer stands in the world while you build. It appears when you press Play (select it in the Explorer to see it)',
    'Scripts you put in the character come along to the new body, and humanoid.RigType now says B6 or B15',
    'Old games are unchanged: they keep the classic B6 body unless you pick something else',
  ],
};
