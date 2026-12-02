export default {
  id: 'crash-test-dummy', name: 'Crash Test Dummy', version: '0.8.2', time: 1796083200, tag: 'Engine',
  summary: 'Crash a car and the driver now flies out with it and lands, instead of stopping dead in mid-air and then skating along the road on their hands and knees.',
  items: [
    'Fixed knocked-over bodies skating across the ground on their hands and knees, flipping over and over, and never slowing down enough to get up: a ragdoll\'s muscles can bend the body but can no longer push it along the floor',
    'Getting thrown out of a car that flips over now keeps the car\'s speed, so you fly out with it instead of stopping dead in the air while the car carries on without you',
    'Jumping out of or being knocked off a moving seat (a car, a boat, a train) also keeps its speed',
    'Thrown out of a flipping car, your body no longer pops up on top of the seat first, and for a moment it passes through the car instead of being batted about by its roll cage',
  ],
};
