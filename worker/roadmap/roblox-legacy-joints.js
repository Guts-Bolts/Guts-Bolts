export default {
  id: 'roblox-legacy-joints', title: 'Roblox imports keep their joints', status: 'done', version: '0.8.3', pr: 528, time: 1798010000,
  text: 'From the Roblox import audit: Motor6D, Motor and Glue were dropped and Welds lost their offsets, so imported rigs, NPCs, vehicles and doors fell apart. They now import (and export) with C0 and C1, and hinge limits come across.',
};
