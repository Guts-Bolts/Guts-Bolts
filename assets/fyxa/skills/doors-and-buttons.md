# Doors, buttons and things that react

Use this for doors, gates, levers, buttons, traps, pressure pads and anything a player touches, clicks or presses E on.

Three ways a player can trigger something (all in a Script on the server):
- Touch: part.Touched:Connect(function(hit) local player = game.Players:GetPlayerFromCharacter(hit.Parent) if player then ... end end)
- Press a key near it: insert_object "ProximityPrompt" inside the part, then prompt.Triggered:Connect(function(player) ... end). Set ActionText ("Open"), ObjectText, HoldDuration and MaxActivationDistance.
- Click it: insert_object "ClickDetector" inside the part, then detector.MouseClick:Connect(function(player) ... end). insert_object "Click Button" is a ready-made one.

Moving a door smoothly with TweenService:
  local TweenService = game:GetService("TweenService")
  local door = script.Parent
  local closed = door.CFrame
  local open = closed * CFrame.new(0, door.Size.Y, 0)  -- slide up by its height
  local info = TweenInfo.new(0.6)
  local isOpen = false
  door.ProximityPrompt.Triggered:Connect(function()
      isOpen = not isOpen
      TweenService:Create(door, info, {CFrame = isOpen and open or closed}):Play()
  end)

Keep moving doors Anchored. A cooldown (a "busy" flag or time()) stops spamming.
Test: playtest start, playtest_input press {keys: ["E"]} near it, or click {part: "Door"}, then screenshot.
