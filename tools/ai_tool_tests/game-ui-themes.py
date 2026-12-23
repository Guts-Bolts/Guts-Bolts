TITLE = 'The engine reference explains the built-in UI themes, and scripts can change them'


def run(m, t):
    d = m.call("get_engine_info", topic="concepts")
    text = d.get("text", "") if t.ok(d) else ""
    for word in ("CoreUiTheme", "CoreUiStyle", "PlayerListPosition", "HealthBarPosition", "HotbarPosition", "DeathText", "Built-in UI"):
        t.check(word in text, "concepts mention " + word, None)
    r = m.call("run_lua", code='local sg = game:GetService("StarterGui") sg:SetCore("CoreUiTheme", "Neon") '
                               'sg:SetCore("CoreUiStyle", { PlayerListPosition = "TopLeft" }) '
                               'local st = sg:GetCore("CoreUiStyle") print(st.Theme .. "/" .. st.PlayerListPosition) '
                               'sg:SetCore("CoreUiStyle", { Theme = "Modern", PlayerListPosition = "TopRight" })')
    t.check(t.ok(r) and "Neon/TopLeft" in str(r), "run_lua changes the built-in UI theme and reads it back", r)
