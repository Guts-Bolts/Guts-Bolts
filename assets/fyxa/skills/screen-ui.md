# Screen UI: counters, buttons, menus

Use this for anything on the player's screen: a coins counter, a health bar, a menu, a shop window, a button.

1. Make the layout in one call with create_ui. Example coin counter:
   create_ui {ui: {class: "ScreenGui", name: "HUD", children: [{class: "TextLabel", name: "Coins", props: {Size: [0, 200, 0, 50], Position: [0, 10, 0, 10], Text: "Coins: 0", TextScaled: true}}]}}
   - Size and Position are [xScale, xOffset, yScale, yOffset]: scale is a part of the screen (0-1), offset is pixels. [0.5, 0, 0.5, 0] is the middle; AnchorPoint [0.5, 0.5] centres the object on that point.
   - Colours are [r, g, b] from 0 to 1. UICorner rounds corners, UIStroke adds an outline, UIListLayout stacks children.
2. Put the behaviour in a LocalScript inside the ScreenGui (create_script {type: "LocalScript", parent: the ScreenGui}). Buttons: button.MouseButton1Click:Connect(function() ... end).
3. Anything that changes the game (buying, giving items, money) must go to the server: the LocalScript calls a RemoteEvent's :FireServer(...), and a Script checks it and does the change.
4. Where it goes: StarterGui is copied to every player when they spawn; each player sees their own copy (in their PlayerGui). Text over a part: BillboardGui. On a part's face: SurfaceGui.
5. Check it: playtest start, screenshot (the UI shows during a playtest), playtest_input click {button: "Buy"}, get_errors {run: "latest"}, playtest stop.
