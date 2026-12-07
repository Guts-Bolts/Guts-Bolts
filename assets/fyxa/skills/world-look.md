# The look of the world: terrain, sky, weather and light

Use this for hills, islands, lakes, time of day, fog, rain, snow, storms or "make it look spooky / nice".

Ground (terrain is a height map: Grass, Dirt, Sand, Rock, Snow, Mud; no caves or overhangs, use parts for those):
- terrain {action: "generate", hills: 0.6, seed: 3} for rolling hills; {action: "flat", material: "Grass"} for flat ground.
- terrain {action: "brush", brush: "Flatten", position, radius} before placing a building; Raise / Lower / Smooth / Paint too, and `points` for a road or river along a line.
- terrain {action: "water", level: 2} adds water; terrain {action: "height_at", points: [[x, z]]} tells you the ground height so you put things ON the ground.

Sky and mood: set_atmosphere {preset: "sunset"}. Presets: day, morning, sunset, night, foggy, spooky, rainy, stormy, snowy, space. Exact values win over the preset: clock_time (0-24), brightness, ambient, fog, fog_density, fog_color.
Weather: set_atmosphere {weather: "Rain", weather_intensity: 0.7}. Choices: Clear, Rain, Snow, Storm (lightning), Supercell (grows tornadoes), Fog, Blizzard, Sandstorm.
Lights: insert_object "PointLight" or "SpotLight" inside a part, Neon material glows, "Lamp Post" is a ready-made street lamp. insert_object "Day/Night Cycle" makes time pass.

Always finish with a screenshot to check how it looks, and change it if something is off.
