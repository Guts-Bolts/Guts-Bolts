# Cars and vehicles

Use this for cars, karts, boats, racing and anything a player drives.

Ready-made (insert_object):
- "Car": sit in the driver's seat and drive with W/A/S/D. It uses a VehicleSeat and needs no script.
- "Buggy": a car with real suspension (each wheel bounces on its own spring).
- "Motor Cart": hop on and drive with the arrow keys.
- "Boat": sit in it and steer with W/A/S/D on water.
- "Bumpy Road": speed bumps, potholes and a jump to try the springs on.

How a car works: a Model with a VehicleSeat; wheels called "Wheel" in its Model hang on springs. A script can read or set the seat's Throttle (1 forward, -1 back, 0 off) and Steer to drive an empty car.

Spawning a car from a button (safe way):
1. Keep the car Model in ServerStorage.
2. A LocalScript on the button calls a RemoteEvent's :FireServer() with no position or car data.
3. The server Script checks a cooldown and how many cars that player already has, then clones the car, places it next to the player's character, and parents it to workspace.
Never let the client choose the car's position or spawn objects directly.

Racing: a start line and a finish part with Touched, time() for lap times, and add_game_system leaderboard {stats: ["Wins"]}.
Test: playtest start, then playtest_input hold {keys: ["W"], seconds: 2} while seated, screenshot.
