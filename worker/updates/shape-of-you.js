export default {
  id: 'shape-of-you', name: 'Shape of You', version: '0.8.3', time: 1797987400, tag: 'Engine',
  summary: 'Be taller, shorter, a dog, a ball or a car: characters can be any size and any shape, and games get the last word.',
  items: [
    'Body size sliders on the Avatar page: height, width, thickness, head, body type and proportions. Games show you at that size',
    'Pick B6 or B15 on the Avatar page for games that let players choose their body',
    'Studio: Avatar Settings has Body, Clothing and Movement tabs, with a picture of who could turn up',
    'Games can set the smallest and biggest size, give everyone a uniform, take off accessories (or just the huge ones), swap body parts and use their own animations',
    'Ready-made characters that aren\'t people: a dog, a rolling ball and a car, each with a script to take apart',
    'My own controller: switch the built-in walking off and move the character with your own script (humanoid.EvaluateStateMachine)',
    'Scripts: HumanoidDescription holds sizes, body parts and animations, plus SetAccessories and GetAccessories',
    'Scripts: Players:CreateHumanoidModelFromDescription makes a dressed NPC (B6 or B15), GetHumanoidDescriptionFromUserId looks up what somebody wears, and player:LoadCharacterWithHumanoidDescription respawns them in an outfit',
    'StarterPlayer settings work in scripts: CharacterWalkSpeed, CharacterJumpHeight, CameraMode, LoadCharacterAppearance and more',
    'Auto jump, CameraOffset, BreakJointsOnDeath and RequiresNeck do what they say now',
  ],
};
