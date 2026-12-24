export default {
  id: 'right-behind-you', name: 'Right Behind You', version: '0.8.3', time: 1798138378, tag: 'Engine',
  summary: 'A new Follow camera that swings round behind you by itself, so you never have to drag to look.',
  items: [
    'New camera type: Follow. It glides smoothly after you and turns to face the way you\'re going, so you don\'t have to drag the mouse or swipe to look around',
    'You can still drag to look: it waits a moment, then swings back behind you',
    'It doesn\'t spin round when you come back towards it, or when you respawn somewhere else',
    'It still keeps out of walls like the normal camera, and works with the mouse, touch screens and controllers',
    'For game makers: pick it for your whole game in Studio\'s Player panel (Camera Type: Follow), or from a script with workspace.CurrentCamera.CameraType = Enum.CameraType.Follow',
  ],
};
