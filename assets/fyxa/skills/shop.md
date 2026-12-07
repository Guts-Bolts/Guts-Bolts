# Shop: buy items with points

Use this for shops, stores, upgrades bought with coins, or "buy a sword" requests.

Easiest: add_game_system {system: "shop", currency: "Coins", title: "Shop", items: [{name: "Sword", price: 50, item: "Classic Sword"}, {name: "Speed", price: 100, item: "Speed Coil"}]}.
- item is a Tool in the game ("#42" or a path) or a ready-made gear name: "Classic Sword", "Rocket Launcher", "Speed Coil", "Gravity Coil", "Blaster", "Bomb".
- It adds a shop window on screen, the RemoteEvents, and keeps the Tools in ServerStorage.ShopItems. Bought items come back after the player respawns.
- It uses the leaderboard's `currency` number and adds the leaderboard if it is missing. Players need a way to earn it: collectibles (coins), rounds (wins) or your own Script.

Your own shop: a button (create_ui) whose LocalScript calls a RemoteEvent's :FireServer("Sword"). The server Script looks up the price itself (never trust a price sent by the client), checks the player has enough, takes it from leaderstats, then clones the Tool into player.Backpack. To keep it after respawning, remember what they bought and give it again in player.CharacterAdded.
Test: playtest start, playtest_input click {button: "Buy"}, get_object on the player's Backpack, get_errors {run: "latest"}.
