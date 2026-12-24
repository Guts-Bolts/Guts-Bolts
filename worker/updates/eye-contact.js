export default {
  id: 'eye-contact', name: 'Eye Contact', version: '0.8.3', time: 1796772677, tag: 'Engine',
  summary: 'Characters now look AT the person standing next to them instead of turning away, and hats turn with the head.',
  items: [
    'Heads turned the wrong way: the game took the back of your body for the front, so it looked away from people beside you and at people behind you. Now your head turns toward the nearest person in front of you or beside you (up to 22 studs away)',
    'It looks up at taller people too, instead of down',
    'Hats, hair and face accessories turn with the head now, so they stay on it instead of floating where the head used to point',
    'Roblox-style Accessories (a Handle with a HatAttachment, or anything welded to the head) count as worn on the head too: they turn with it, ride along when you ragdoll, and other players see them move',
    'Other players in your server see your head turn the right way, hats and all',
    'Games can switch it off: tick off "Heads Look at People" in Studio\'s world settings, or set workspace.HeadLook = false in a script',
  ],
};
