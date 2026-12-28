export default {
  id: 'good-fences', name: 'Good Fences', version: '0.8.4', time: 1798485521, tag: 'Engine',
  summary: 'Lamp light stays in its own room, and the web Player draws properly on iPhones and smaller phones.',
  items: [
    'Lamps no longer shine through thin walls into the next room, even with Shadows off: the light stops at the nearest wall',
    'The soft bounce glow from lamps and sunlight stays on its own side of a wall too, and a thin ceiling keeps light out of the room upstairs',
    'Short walls and posts still let light go round them, and glass still lets light through',
    'Phones with less room in their graphics chip get a slightly smaller lamp limit instead of not drawing at all',
    'The web Player\'s sky was black in Safari (and some other browsers refused to draw it): fixed',
    'On iPhones the web Player keeps its buttons out from under the notch and the home bar',
    'Phones too old for 3D in the browser get a plain message saying to update, instead of an error',
  ],
};
