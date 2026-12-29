import time

TITLE = 'The Lua Debugger opens tables up and shows what a function uses from outside it'


def run(m, t):
    dbg = m.call("create_script", parent="ServerScriptService", name="AiLookInside", source="\n".join([
        "local coins = 5",                                                    # 1
        "local player = { name = 'Builder', items = { 'Sword', 'Hat' } }",  # 2
        "local function addCoins(amount)",                                    # 3
        "    coins = coins + amount",                                         # 4
        "    return coins",                                                   # 5
        "end",                                                                # 6
        "addCoins(10)",                                                       # 7
        "print('look-inside-done', coins)",                                   # 8
    ]))
    d = m.call("lua_debugger", action="add_breakpoint", object=dbg["object_id"], line=4)
    t.check(t.ok(d), "add a breakpoint inside addCoins", d)

    m.call("playtest", action="start")
    deadline = time.time() + 20
    while time.time() < deadline:
        d = m.call("lua_debugger", action="status")
        if d.get("paused"):
            break
        time.sleep(0.2)
    t.check(d.get("paused") and d["at"]["line"] == 4, "paused inside addCoins", d)
    names = {v["name"]: v for v in d.get("variables", [])}
    t.check(names.get("amount", {}).get("value") == "10" and names["amount"].get("type") == "number",
            "variables: amount = 10 (a number)", d.get("variables"))
    up = {v["name"]: v for v in d.get("upvalues", [])}
    t.check(up.get("coins", {}).get("value") == "5", "upvalues: coins = 5 (made outside the function)", d.get("upvalues"))

    # Step out to line 8: player is a table there, opened up two levels.
    m.call("lua_debugger", action="step_out")
    deadline = time.time() + 20
    while time.time() < deadline:
        d = m.call("lua_debugger", action="status")
        if d.get("paused") and d["at"]["line"] == 8:
            break
        time.sleep(0.2)
    names = {v["name"]: v for v in d.get("variables", [])}
    player = names.get("player", {})
    kids = {c["name"]: c for c in player.get("children", [])}
    t.check(player.get("type") == "table" and player.get("value") == "{2 items}", "player is a table with 2 items", player)
    t.check(kids.get("name", {}).get("value") == '"Builder"', "inside player: name = \"Builder\"", kids)
    items = {c["name"]: c["value"] for c in kids.get("items", {}).get("children", [])}
    t.check(items == {"[1]": '"Sword"', "[2]": '"Hat"'}, "inside player.items: [1] Sword, [2] Hat", kids.get("items"))
    t.check(names.get("coins", {}).get("value") == "15", "coins is 15 after addCoins(10)", names.get("coins"))

    m.call("lua_debugger", action="clear_breakpoints")
    m.call("lua_debugger", action="continue")
    m.call("playtest", action="stop")
    # Studio is shared with the other test files: take the script away again.
    m.call("run_lua", code="local s = game.ServerScriptService:FindFirstChild('AiLookInside') if s then s:Destroy() end")
