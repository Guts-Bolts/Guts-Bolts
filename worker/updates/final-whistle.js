export default {
  id: 'final-whistle', name: 'Final Whistle', version: '0.8.2', time: 1796181383, tag: 'Engine',
  summary: 'Everything that got in the way while building Football Frenzy is fixed, and AI helpers can now play-test a game like a real player.',
  items: [
    'Hide name tags properly: Humanoid.DisplayDistanceType (Viewer, Subject, None), NameDisplayDistance 0 and a blank DisplayName all work now',
    'HealthDisplayType and HealthDisplayDistance work too, and StarterGui:SetCoreGuiEnabled hides the health bar, chat and backpack, not just emotes and the player list',
    'A WeldConstraint now holds a helmet, a ball or anything else to a character or an NPC, instead of letting it fall through the floor',
    'New plain NPC in Insert Object: a character with a Humanoid that your scripts walk and animate, and that never chases anyone',
    'The Humanoid shows in the game tree, in GetChildren and in the AI tools, like on Roblox',
    'Humanoid:SetStateEnabled works (turn off jumping, for example), and CanTouch, CanQuery and FallenPartsDestroyHeight do what they say',
    'Roblox properties that are kept but do nothing yet now print one warning, so you know why nothing happened',
    'New built-in sounds: whistle, final_whistle, crowd, cheer, applause, buzzer and kick. AI helpers get the full list',
    'AI helpers can press and hold keys and click buttons in a playtest, take screenshots with the game\'s UI or from any angle, move the camera, run code on the player\'s side, wait for prints from code that waits, and save the game',
  ],
};
