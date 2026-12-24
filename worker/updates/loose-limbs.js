export default {
  id: 'loose-limbs', name: 'No More Loose Limbs', version: '0.8.3', time: 1798010000, tag: 'Studio',
  summary: 'Roblox models keep their joints when you import them, so characters, cars and doors hold together.',
  items: [
    'Motor6D, Motor and Glue joints used to be left out when importing a Roblox file; now they come across',
    'Welds keep their exact offsets (C0 and C1) instead of welding parts wherever they happened to be',
    'Joints inside a character still let its animations move the arms and legs',
    'Hinges keep their swing limits, and exporting back to Roblox writes the joints the same way',
  ],
};
