export default {
  id: 'steady-bodies', name: 'Steady Bodies', version: '0.8.2', time: 1796062168, tag: 'Engine',
  summary: 'Ragdolls stop spazzing out and spinning, hats stay on heads, and balls and cylinders are finally round when things hit them.',
  items: [
    'Fixed knocked-over players spinning round and round on their belly like a breakdancer: the ragdoll\'s muscles can no longer spin the whole body',
    'Fixed dead bodies slowly creeping and turning in circles for ever (at the bottom of stairs, in a V between two slopes): bodies now grip the floor and come to rest',
    'A body never gains speed from being pushed out of a wall or floor, so it can\'t throw itself about',
    'An arm poking into a wall when you die now slides gently out of it instead of popping out and flinging the body',
    'Hats and accessories fit a bundle\'s head: bigger, smaller or taller heads no longer leave hats floating above them or sunk inside',
    'Accessories that are a single part (like imported mesh hats) now count as hats: they turn with the head and stay on it when you ragdoll',
    'Pieces deep inside an accessory (a feather in a group on a hat) now move with the head on other players\' screens too',
    'Balls and cylinders are round for bullets, raycasts and ragdolls: shots no longer hit the empty corners of a ball, and bodies lie on a ball instead of on thin air',
  ],
};
