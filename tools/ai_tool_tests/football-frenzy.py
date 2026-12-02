TITLE = 'Football Frenzy fixes: name tags, health bar, NPCs, welds on characters, playtest input, UI screenshots, waiting prints, save'


def run(m, t):
    # Sounds the AI can use, listed.
    d = m.call("get_engine_info", topic="sounds")
    text = str(d)
    for s in ("whistle", "crowd", "cheer"):
        t.check(s in text, "sounds list has " + s, None)

    # The camera line in the guide no longer says there's no camera to control.
    d = m.call("get_engine_info", topic="concepts")
    t.check("CurrentCamera" in str(d), "concepts explain workspace.CurrentCamera", None)

    # A plain NPC: a Humanoid you can see and script, that doesn't chase.
    d = m.call("insert_object", kind="NPC", name="FfKeeper")
    t.check(t.ok(d), "insert a plain NPC", d)
    tree = m.call("get_game_tree")
    t.check("Humanoid (Humanoid)" in str(tree), "the game tree shows the Humanoid", None)
    r = m.call("run_lua", code='local npc = workspace:FindFirstChild("FfKeeper") local names = {} '
                               'for _, c in ipairs(npc:GetChildren()) do names[#names + 1] = c.ClassName end '
                               'print(table.concat(names, ","), npc:FindFirstChildOfClass("Humanoid") ~= nil)')
    t.check("Humanoid" in str(r.get("output")) and "true" in str(r.get("output")), "GetChildren lists the Humanoid", r)

    # Name tag switch.
    r = m.call("run_lua", code='local h = workspace.FfKeeper.Humanoid h.DisplayDistanceType = Enum.HumanoidDisplayDistanceType.None '
                               'h.NameDisplayDistance = 0 print(h.DisplayDistanceType, h.NameDisplayDistance)')
    t.check(t.ok(r) and "None 0" in str(r.get("output")), "DisplayDistanceType and NameDisplayDistance stick", r)

    # Kept properties that do nothing say so.
    r = m.call("run_lua", code='local p = Instance.new("Part") p.Massless = true')
    t.check("doesn't change anything" in str(r), "a kept property warns once", r)

    # Playtest: health bar off, a helmet welded to the NPC's head stays on.
    m.call("create_script", parent="StarterPlayer.StarterPlayerScripts", name="FfHud", kind="LocalScript",
           source='game:GetService("StarterGui"):SetCoreGuiEnabled(Enum.CoreGuiType.Health, false)\n'
                  'local g = Instance.new("ScreenGui") g.Name = "FfMenu" g.Parent = game.Players.LocalPlayer:WaitForChild("PlayerGui")\n'
                  'local b = Instance.new("TextButton") b.Name = "FfPlay" b.Text = "Kick Off" b.Size = UDim2.new(0, 200, 0, 60)\n'
                  'b.Position = UDim2.new(0.5, -100, 0.5, -30) b.Parent = g\n'
                  'b.MouseButton1Click:Connect(function() b.Text = "Clicked" print("FF clicked") end)\n')
    m.call("run_lua", code='local head = workspace.FfKeeper.Head local h = Instance.new("Part") h.Name = "FfHelmet" '
                           'h.Size = Vector3.new(1, 1, 1) h.CFrame = head.CFrame * CFrame.new(0, 0.6, 0) h.Anchored = false h.CanCollide = false '
                           'h.Parent = workspace local w = Instance.new("WeldConstraint") w.Part0 = head w.Part1 = h w.Parent = h')
    d = m.call("playtest", action="start")
    t.check(t.ok(d) and d.get("playing"), "playtest start", d)
    r = m.call("run_lua", code='task.wait(1.5) local h = workspace.FfHelmet local head = workspace.FfKeeper.Head '
                               'print("gap", math.floor((h.Position - head.Position).Magnitude * 10 + 0.5) / 10)')
    out = " ".join(r.get("output", []))
    t.check("gap" in out, "run_lua waits for prints after task.wait", r)
    try:
        gap = float(out.split("gap")[-1].split()[0])
    except Exception:
        gap = 99
    t.check(gap < 1.5, "the welded helmet stays on the NPC's head", r)

    r = m.call("run_lua", side="client", code='print("client", game.Players.LocalPlayer ~= nil, '
                                              'game:GetService("StarterGui"):GetCoreGuiEnabled(Enum.CoreGuiType.Health))')
    t.check("client true false" in str(r.get("output")), "client run_lua sees LocalPlayer and the Health switch off", r)

    d = m.call("playtest_input", action="status")
    t.check(t.ok(d) and "Kick Off" in str(d.get("ui_on_screen")), "status lists the button on screen", d)
    d = m.call("playtest_input", action="click", button="Kick Off")
    t.check(t.ok(d) and "Clicked" in str(d.get("ui_on_screen")), "clicking the button runs its script", d)

    before = (m.call("playtest_input").get("character") or {}).get("position")
    d = m.call("playtest_input", action="hold", keys=["W"], seconds=1.0)
    after = (d.get("character") or {}).get("position")
    moved = before and after and sum((a - b) ** 2 for a, b in zip(before, after)) ** 0.5
    t.check(t.ok(d) and moved and moved > 1.0, "holding W walks the character", {"before": before, "after": after, "d": d})
    d = m.call("playtest_input", action="press", keys=["Nope"])
    t.check(t.code(d) == "UNKNOWN_KEY", "an unknown key is refused", d)

    d = m.call("screenshot")
    t.check(t.ok(d) and d.get("ui") is True, "a playtest screenshot has the UI on it", d)
    d = m.call("screenshot", camera={"object": "FfKeeper", "angle": "top", "distance": 15})
    t.check(t.ok(d) and d.get("ui") is False, "screenshot from an angle", d)
    d = m.call("camera", action="set", position=[0, 10, 10], look_at=[0, 0, 0])
    t.check(t.code(d) == "PLAYTEST_RUNNING", "camera won't move during a playtest", d)
    m.call("playtest", action="stop")

    d = m.call("camera", action="set", position=[0, 20, 30], look_at=[0, 0, 0])
    t.check(t.ok(d) and abs(d["position"][1] - 20) < 0.5, "camera set moves Studio's camera", d)

    d = m.call("save_game", action="save_as", name="FfTestSave", overwrite=True)
    t.check(t.ok(d) and d.get("file", "").endswith("FfTestSave.gbscene") and not d.get("unsaved_changes"), "save_game save_as", d)
    d = m.call("save_game", action="status")
    t.check(t.ok(d) and d.get("saved"), "save_game status", d)
